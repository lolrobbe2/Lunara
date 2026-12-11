#include <runtime/managed_heap.hpp>

#include <runtime/value.hpp>
#include <runtime/closure.hpp>

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace lunara::runtime
{
    struct ManagedHeapState final
    {
        std::vector<std::weak_ptr<GCObject>> objects;
        // Finalizable objects must survive until the collector runs their
        // finalizer. Legacy weak-key tables also defer value reclamation by one
        // cycle; neither category is treated as an external root.
        std::vector<std::shared_ptr<GCObject>> finalizerPins;
        std::vector<std::shared_ptr<GCObject>> deferredWeakValues;
        bool collecting = false;
    };

    void GCObject::pinForFinalization()
    {
        const std::shared_ptr<ManagedHeapState> state = heapState_;
        std::shared_ptr<GCObject> self = weak_from_this().lock();
        if (!state || !self)
        {
            return;
        }

        const auto existing = std::find_if(state->finalizerPins.begin(),
            state->finalizerPins.end(),
            [this](const std::shared_ptr<GCObject>& pinned)
            {
                return pinned.get() == this;
            });
        if (existing == state->finalizerPins.end())
        {
            state->finalizerPins.push_back(std::move(self));
        }
    }

    namespace
    {
        struct TraceContext final
        {
            const std::unordered_set<const GCObject*>* managedObjects = nullptr;
            std::unordered_set<const GCObject*>* marked = nullptr;
            std::vector<const GCObject*>* worklist = nullptr;
            std::unordered_map<const GCObject*, std::size_t>* incoming = nullptr;
            bool countIncoming = false;
        };

        void visitObject(const GCObject* object, void* opaqueContext)
        {
            if (object == nullptr || opaqueContext == nullptr)
            {
                return;
            }

            auto& context = *static_cast<TraceContext*>(opaqueContext);
            if (!context.managedObjects->contains(object))
            {
                return;
            }

            if (context.countIncoming)
            {
                ++(*context.incoming)[object];
                return;
            }

            if (context.marked->insert(object).second)
            {
                context.worklist->push_back(object);
            }
        }

        void pruneExpired(ManagedHeapState& state)
        {
            state.objects.erase(
                std::remove_if(state.objects.begin(), state.objects.end(),
                    [](const std::weak_ptr<GCObject>& object)
                    {
                        return object.expired();
                    }),
                state.objects.end());
        }

        void drainMarkWorklist(
            std::vector<const GCObject*>& worklist,
            const std::unordered_set<const GCObject*>& managedObjects,
            std::unordered_set<const GCObject*>& marked)
        {
            TraceContext context;
            context.managedObjects = &managedObjects;
            context.marked = &marked;
            context.worklist = &worklist;

            while (!worklist.empty())
            {
                const GCObject* object = worklist.back();
                worklist.pop_back();
                object->trace(&visitObject, &context);
            }
        }

        void processEphemerons(
            const std::vector<std::shared_ptr<GCObject>>& liveObjects,
            const std::unordered_set<const GCObject*>& managedObjects,
            std::unordered_set<const GCObject*>& marked,
            std::vector<const GCObject*>& worklist)
        {
            // Ephemeron values become reachable only after their keys are
            // reachable. Repeat until no value adds another reachable key.
            for (;;)
            {
                const std::size_t markedBefore = marked.size();

                TraceContext markContext;
                markContext.managedObjects = &managedObjects;
                markContext.marked = &marked;
                markContext.worklist = &worklist;

                for (const std::shared_ptr<GCObject>& object : liveObjects)
                {
                    const Table* table = dynamic_cast<const Table*>(object.get());
                    if (table == nullptr || !table->usesEphemeronSemantics())
                    {
                        continue;
                    }

                    for (const auto& [key, value] : table->entries)
                    {
                        const GCObject* keyObject = managedObjectFromTableKey(key);
                        const bool keyIsReachable = keyObject == nullptr
                            || !managedObjects.contains(keyObject)
                            || marked.contains(keyObject);

                        if (keyIsReachable)
                        {
                            traceValueReferences(value, &visitObject, &markContext);
                        }
                    }
                }

                drainMarkWorklist(worklist, managedObjects, marked);
                if (marked.size() == markedBefore)
                {
                    return;
                }
            }
        }

        [[nodiscard]] bool isManagedAndUnmarked(
            const GCObject* object,
            const std::unordered_set<const GCObject*>& managedObjects,
            const std::unordered_set<const GCObject*>& marked)
        {
            return object != nullptr
                && managedObjects.contains(object)
                && !marked.contains(object);
        }

        [[nodiscard]] std::shared_ptr<GCObject> retainObject(const Value& value)
        {
            if (const TablePtr* table = std::get_if<TablePtr>(&value.storage()))
            {
                return *table;
            }
            if (const ClosurePtr* closure = std::get_if<ClosurePtr>(&value.storage()))
            {
                return *closure;
            }
            if (const NativeFunctionPtr* native = std::get_if<NativeFunctionPtr>(&value.storage()))
            {
                return *native;
            }
            if (const UserdataPtr* userdata = std::get_if<UserdataPtr>(&value.storage()))
            {
                return *userdata;
            }
            return {};
        }

        void clearWeakEntries(
            Table& table,
            const std::unordered_set<const GCObject*>& managedObjects,
            const std::unordered_set<const GCObject*>& reachableBeforeFinalizers,
            const std::unordered_set<const GCObject*>& reachableIncludingFinalizers,
            std::vector<std::shared_ptr<GCObject>>& deferredWeakValues,
            std::unordered_set<const GCObject*>& deferredWeakSet)
        {
            const WeakTableMode mode = table.weakMode();
            if (!mode.isWeak())
            {
                return;
            }

            for (auto iterator = table.entries.begin(); iterator != table.entries.end();)
            {
                const GCObject* keyObject = managedObjectFromTableKey(iterator->first);
                const GCObject* valueObject = managedObjectFromValue(iterator->second);

                const bool deadWeakKey = mode.weakKeys
                    && isManagedAndUnmarked(keyObject, managedObjects,
                        reachableIncludingFinalizers);
                const bool deadWeakValue = mode.weakValues
                    && isManagedAndUnmarked(valueObject, managedObjects,
                        reachableBeforeFinalizers);

                if (deadWeakKey || deadWeakValue)
                {
                    // Lua 5.0/5.1 weak-key tables keep their values alive for
                    // the current cycle. Retain the value as a collector-owned
                    // temporary until the next collection, without counting it
                    // as a program root.
                    if (deadWeakKey && !mode.weakValues
                        && !table.usesEphemeronSemantics()
                        && valueObject != nullptr
                        && managedObjects.contains(valueObject)
                        && deferredWeakSet.insert(valueObject).second)
                    {
                        std::shared_ptr<GCObject> retained = retainObject(iterator->second);
                        if (retained)
                        {
                            deferredWeakValues.push_back(std::move(retained));
                        }
                    }
                    iterator = table.entries.erase(iterator);
                }
                else
                {
                    ++iterator;
                }
            }
        }

        void addFinalizerWarning(GarbageCollectionStats& stats, std::string warning)
        {
            ++stats.finalizerErrors;
            stats.finalizerWarnings.push_back(std::move(warning));
        }

        struct FinalizerEntry final
        {
            std::shared_ptr<GCObject> object;
            FinalizableObject* finalizable = nullptr;
        };

        [[nodiscard]] Value finalizerTargetValue(const std::shared_ptr<GCObject>& object)
        {
            if (const std::shared_ptr<Table> table = std::dynamic_pointer_cast<Table>(object))
            {
                return Value(table);
            }
            if (const std::shared_ptr<Userdata> userdata = std::dynamic_pointer_cast<Userdata>(object))
            {
                return Value(userdata);
            }
            return Value::nil();
        }
    }

    ManagedHeap::ManagedHeap()
        : state_(std::make_shared<ManagedHeapState>())
    {
    }

    ManagedHeap::~ManagedHeap() noexcept
    {
        if (!state_ || state_->collecting)
        {
            return;
        }

        // Break any managed cycles and the heap/finalizer-pin ownership cycle.
        // Interpreter users should call BytecodeInterpreter::close() first when
        // language-level finalizers must run with VM invocation support.
        for (const std::weak_ptr<GCObject>& weakObject : state_->objects)
        {
            if (const std::shared_ptr<GCObject> object = weakObject.lock())
            {
                object->clearReferences();
            }
        }
        state_->finalizerPins.clear();
        state_->deferredWeakValues.clear();
        state_->objects.clear();
    }

    void ManagedHeap::registerObject(const std::shared_ptr<GCObject>& object)
    {
        state_->objects.emplace_back(object);
    }


    GarbageCollectionStats ManagedHeap::finalizeAll(const FinalizerInvoker& finalizerInvoker)
    {
        GarbageCollectionStats stats;
        if (!state_)
        {
            return stats;
        }
        if (state_->collecting)
        {
            throw std::logic_error("Runtime finalization cannot be re-entered.");
        }

        state_->collecting = true;
        struct CollectionFlagReset final
        {
            bool& flag;
            ~CollectionFlagReset() { flag = false; }
        } collectionFlagReset{ state_->collecting };

        pruneExpired(*state_);
        std::vector<std::shared_ptr<GCObject>> liveObjects;
        liveObjects.reserve(state_->objects.size());
        for (const std::weak_ptr<GCObject>& weakObject : state_->objects)
        {
            if (std::shared_ptr<GCObject> object = weakObject.lock())
            {
                liveObjects.push_back(std::move(object));
            }
        }
        stats.objectsBefore = liveObjects.size();

        std::vector<FinalizerEntry> finalizers;
        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            FinalizableObject* finalizable = dynamic_cast<FinalizableObject*>(object.get());
            if (finalizable != nullptr && finalizable->isFinalizerRegistered()
                && !finalizable->isFinalized())
            {
                finalizers.push_back({ object, finalizable });
            }
        }
        std::sort(finalizers.begin(), finalizers.end(),
            [](const FinalizerEntry& left, const FinalizerEntry& right)
            {
                return left.finalizable->finalizerOrder() > right.finalizable->finalizerOrder();
            });

        for (const FinalizerEntry& entry : finalizers)
        {
            const Value handler = entry.finalizable->finalizerHandler();
            if (handler.isNil())
            {
                entry.finalizable->markFinalized();
                continue;
            }
            if (!finalizerInvoker)
            {
                addFinalizerWarning(stats,
                    "A finalizable object was found during shutdown, but no VM finalizer invoker was supplied.");
                continue;
            }

            entry.finalizable->markFinalized();
            try
            {
                finalizerInvoker(handler, finalizerTargetValue(entry.object));
                ++stats.finalizersRun;
            }
            catch (const std::exception& exception)
            {
                ++stats.finalizersRun;
                addFinalizerWarning(stats, exception.what());
            }
            catch (...)
            {
                ++stats.finalizersRun;
                addFinalizerWarning(stats, "A shutdown finalizer raised an unknown exception.");
            }
        }

        // Finalizers may allocate additional managed objects. They are not
        // added to this shutdown's finalizer snapshot, but every still-live
        // object registered during callbacks must also have its references
        // cleared before the heap is closed.
        std::unordered_set<const GCObject*> knownObjects;
        knownObjects.reserve(state_->objects.size());
        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            knownObjects.insert(object.get());
        }
        for (const std::weak_ptr<GCObject>& weakObject : state_->objects)
        {
            if (std::shared_ptr<GCObject> object = weakObject.lock())
            {
                if (knownObjects.insert(object.get()).second)
                {
                    liveObjects.push_back(std::move(object));
                }
            }
        }

        // Closing a runtime invalidates all managed objects, even if a finalizer
        // stored one elsewhere. This mirrors state shutdown: resurrection cannot
        // extend an object's lifetime beyond the owning Lua state.
        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            object->clearReferences();
            ++stats.objectsCleared;
        }
        state_->finalizerPins.clear();
        state_->deferredWeakValues.clear();
        state_->objects.clear();
        liveObjects.clear();
        stats.objectsAfter = objectCount();
        stats.objectsReclaimed = stats.objectsBefore > stats.objectsAfter
            ? stats.objectsBefore - stats.objectsAfter
            : 0;
        return stats;
    }

    std::size_t ManagedHeap::objectCount() const noexcept
    {
        if (!state_)
        {
            return 0;
        }

        std::size_t count = 0;
        for (const std::weak_ptr<GCObject>& object : state_->objects)
        {
            if (!object.expired())
            {
                ++count;
            }
        }
        return count;
    }

    GarbageCollectionStats ManagedHeap::collect(const FinalizerInvoker& finalizerInvoker)
    {
        GarbageCollectionStats stats;
        if (!state_)
        {
            return stats;
        }
        if (state_->collecting)
        {
            throw std::logic_error("Garbage collection cannot be re-entered from a finalizer.");
        }

        state_->collecting = true;
        struct CollectionFlagReset final
        {
            bool& flag;
            ~CollectionFlagReset() { flag = false; }
        } collectionFlagReset{ state_->collecting };

        pruneExpired(*state_);

        // Hold one temporary reference to each registered object. This stabilizes
        // the shared_ptr root-count comparison until sweeping is complete.
        std::vector<std::shared_ptr<GCObject>> liveObjects;
        liveObjects.reserve(state_->objects.size());
        for (const std::weak_ptr<GCObject>& weakObject : state_->objects)
        {
            if (std::shared_ptr<GCObject> object = weakObject.lock())
            {
                liveObjects.push_back(std::move(object));
            }
        }

        stats.objectsBefore = liveObjects.size();
        if (liveObjects.empty())
        {
            return stats;
        }

        std::unordered_set<const GCObject*> managedObjects;
        managedObjects.reserve(liveObjects.size());
        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            managedObjects.insert(object.get());
        }

        // Root accounting must include weak fields because they still own
        // shared_ptr handles in this transitional storage model.
        std::unordered_map<const GCObject*, std::size_t> incomingEdges;
        incomingEdges.reserve(liveObjects.size());
        TraceContext countContext;
        countContext.managedObjects = &managedObjects;
        countContext.incoming = &incomingEdges;
        countContext.countIncoming = true;

        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            object->traceAll(&visitObject, &countContext);
        }

        // Collector-owned pins keep finalizable objects alive until their
        // finalization cycle and preserve legacy weak-key values for one cycle.
        std::unordered_map<const GCObject*, std::size_t> collectorPins;
        for (const std::shared_ptr<GCObject>& object : state_->finalizerPins)
        {
            ++collectorPins[object.get()];
        }
        for (const std::shared_ptr<GCObject>& object : state_->deferredWeakValues)
        {
            ++collectorPins[object.get()];
        }

        std::vector<const GCObject*> worklist;
        worklist.reserve(liveObjects.size());
        std::unordered_set<const GCObject*> reachable;
        reachable.reserve(liveObjects.size());

        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            const std::size_t internalReferences = incomingEdges[object.get()];
            const std::size_t expectedInternalReferences = internalReferences
                + collectorPins[object.get()] + 1U;
            const long strongReferences = object.use_count();
            if (strongReferences > 0
                && static_cast<std::size_t>(strongReferences) > expectedInternalReferences)
            {
                ++stats.roots;
                if (reachable.insert(object.get()).second)
                {
                    worklist.push_back(object.get());
                }
            }
        }

        drainMarkWorklist(worklist, managedObjects, reachable);
        processEphemerons(liveObjects, managedObjects, reachable, worklist);
        const std::unordered_set<const GCObject*> reachableBeforeFinalizers = reachable;

        // Previous-cycle deferred references are no longer roots. The current
        // liveObjects snapshot keeps them valid until this collection sweeps.
        state_->deferredWeakValues.clear();

        // Objects registered for finalization are temporarily resurrected when
        // otherwise unreachable. Their strong graph must survive the callback.
        std::vector<FinalizerEntry> finalizers;
        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            FinalizableObject* finalizable = dynamic_cast<FinalizableObject*>(object.get());
            if (finalizable != nullptr && finalizable->isFinalizerRegistered()
                && !finalizable->isFinalized() && !reachable.contains(object.get()))
            {
                finalizers.push_back({ object, finalizable });
            }
        }

        std::sort(finalizers.begin(), finalizers.end(),
            [](const FinalizerEntry& left, const FinalizerEntry& right)
            {
                return left.finalizable->finalizerOrder() > right.finalizable->finalizerOrder();
            });

        std::unordered_set<const GCObject*> finalizingObjects;
        finalizingObjects.reserve(finalizers.size());
        for (const FinalizerEntry& entry : finalizers)
        {
            finalizingObjects.insert(entry.object.get());
            if (reachable.insert(entry.object.get()).second)
            {
                worklist.push_back(entry.object.get());
            }
        }

        drainMarkWorklist(worklist, managedObjects, reachable);
        processEphemerons(liveObjects, managedObjects, reachable, worklist);

        // Weak values to objects being finalized are cleared before callbacks;
        // weak keys to resurrected/finalizing objects survive until a later cycle.
        // A weak table itself being finalized is left intact for its finalizer.
        std::vector<std::shared_ptr<GCObject>> nextCycleWeakKeeps;
        std::unordered_set<const GCObject*> nextCycleWeakKeepSet;
        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            Table* table = dynamic_cast<Table*>(object.get());
            if (table == nullptr || finalizingObjects.contains(table))
            {
                continue;
            }
            clearWeakEntries(*table, managedObjects,
                reachableBeforeFinalizers, reachable,
                nextCycleWeakKeeps, nextCycleWeakKeepSet);
        }
        state_->deferredWeakValues = std::move(nextCycleWeakKeeps);

        // Lua finalizers run in reverse registration order after the regular
        // reachability pass. Errors are warnings and do not abort collection.
        for (const FinalizerEntry& entry : finalizers)
        {
            const Value handler = entry.finalizable->finalizerHandler();

            if (handler.isNil())
            {
                entry.finalizable->markFinalized();
                continue;
            }

            if (!finalizerInvoker)
            {
                addFinalizerWarning(stats,
                    "A finalizable object was found, but no VM finalizer invoker was supplied.");
                continue;
            }

            // Mark before invocation. Reinstalling a finalizable metatable can
            // register another finalization generation for a later collection.
            entry.finalizable->markFinalized();
            try
            {
                finalizerInvoker(handler, finalizerTargetValue(entry.object));
                ++stats.finalizersRun;
            }
            catch (const std::exception& exception)
            {
                ++stats.finalizersRun;
                addFinalizerWarning(stats, exception.what());
            }
            catch (...)
            {
                ++stats.finalizersRun;
                addFinalizerWarning(stats, "A finalizer raised an unknown exception.");
            }
        }

        stats.reachable = reachable.size();

        // Clear all remaining unreachable objects in one sweep. Finalizer
        // candidates and their strongly reachable descendants are in `reachable`.
        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            if (!reachable.contains(object.get()))
            {
                object->clearReferences();
                ++stats.objectsCleared;
            }
        }

        // A finalized object is kept alive through the cycle that executes its
        // finalizer. If it is still unreachable now, release the collector pin;
        // its next/ongoing lifetime is governed by ordinary roots.
        state_->finalizerPins.erase(
            std::remove_if(state_->finalizerPins.begin(), state_->finalizerPins.end(),
                [&reachable](const std::shared_ptr<GCObject>& object)
                {
                    const FinalizableObject* finalizable =
                        dynamic_cast<const FinalizableObject*>(object.get());
                    return finalizable != nullptr && finalizable->isFinalized()
                        && !reachable.contains(object.get());
                }),
            state_->finalizerPins.end());

        liveObjects.clear();
        pruneExpired(*state_);

        stats.objectsAfter = objectCount();
        stats.objectsReclaimed = stats.objectsBefore > stats.objectsAfter
            ? stats.objectsBefore - stats.objectsAfter
            : 0;
        return stats;
    }
}
