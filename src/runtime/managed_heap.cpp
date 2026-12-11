#include <runtime/managed_heap.hpp>

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lunara::runtime
{
    struct ManagedHeapState final
    {
        std::vector<std::weak_ptr<GCObject>> objects;
    };

    namespace
    {
        struct TraceContext final
        {
            std::unordered_map<const GCObject*, std::size_t>* incoming = nullptr;
            std::unordered_set<const GCObject*>* managedObjects = nullptr;
            std::vector<const GCObject*>* worklist = nullptr;
            std::unordered_set<const GCObject*>* marked = nullptr;
            bool markReachable = false;
        };

        void visitObject(const GCObject* object, void* opaqueContext)
        {
            if (object == nullptr || opaqueContext == nullptr)
            {
                return;
            }

            auto& context = *static_cast<TraceContext*>(opaqueContext);
            if (context.markReachable)
            {
                if (context.managedObjects->contains(object)
                    && context.marked->insert(object).second)
                {
                    context.worklist->push_back(object);
                }
                return;
            }

            if (context.managedObjects->contains(object))
            {
                ++(*context.incoming)[object];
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
    }

    ManagedHeap::ManagedHeap()
        : state_(std::make_shared<ManagedHeapState>())
    {
    }

    void ManagedHeap::registerObject(const std::shared_ptr<GCObject>& object)
    {
        state_->objects.emplace_back(object);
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

    GarbageCollectionStats ManagedHeap::collect()
    {
        GarbageCollectionStats stats;
        if (!state_)
        {
            return stats;
        }

        pruneExpired(*state_);

        // Keep one temporary strong handle to every live object during analysis.
        // This makes use_count() comparisons stable for the duration of the pass.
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
            stats.objectsAfter = 0;
            return stats;
        }

        std::unordered_set<const GCObject*> managedObjects;
        managedObjects.reserve(liveObjects.size());
        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            managedObjects.insert(object.get());
        }

        // Count every strong edge that one registered heap object owns to another.
        std::unordered_map<const GCObject*, std::size_t> incomingEdges;
        incomingEdges.reserve(liveObjects.size());
        TraceContext countContext;
        countContext.incoming = &incomingEdges;
        countContext.managedObjects = &managedObjects;

        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            object->trace(&visitObject, &countContext);
        }

        // The temporary liveObjects vector contributes one reference per object.
        // References beyond that temporary plus traced internal edges are roots.
        std::vector<const GCObject*> worklist;
        worklist.reserve(liveObjects.size());
        std::unordered_set<const GCObject*> marked;
        marked.reserve(liveObjects.size());

        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            const std::size_t internalReferences = incomingEdges[object.get()];
            const long strongReferences = object.use_count();
            const std::size_t expectedInternalReferences = internalReferences + 1U;

            if (strongReferences > 0
                && static_cast<std::size_t>(strongReferences) > expectedInternalReferences)
            {
                ++stats.roots;
                if (marked.insert(object.get()).second)
                {
                    worklist.push_back(object.get());
                }
            }
        }

        // Mark every registered object reachable through traced object edges.
        TraceContext markContext;
        markContext.managedObjects = &managedObjects;
        markContext.worklist = &worklist;
        markContext.marked = &marked;
        markContext.markReachable = true;

        while (!worklist.empty())
        {
            const GCObject* object = worklist.back();
            worklist.pop_back();
            object->trace(&visitObject, &markContext);
        }

        stats.reachable = marked.size();

        // Clearing references breaks unreachable shared_ptr cycles. All objects
        // are kept alive by liveObjects until the entire sweep has completed.
        for (const std::shared_ptr<GCObject>& object : liveObjects)
        {
            if (!marked.contains(object.get()))
            {
                object->clearReferences();
                ++stats.objectsCleared;
            }
        }

        liveObjects.clear();
        pruneExpired(*state_);

        stats.objectsAfter = objectCount();
        stats.objectsReclaimed = stats.objectsBefore - stats.objectsAfter;
        return stats;
    }
}
