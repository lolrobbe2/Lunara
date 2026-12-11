#pragma once

#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

namespace lunara::runtime
{
    class GCObject;
    struct ManagedHeapState;

    /**
     * @brief Visits one managed object referenced by another managed object.
     *
     * The visitor receives a non-owning pointer. Implementations must not retain
     * that pointer beyond the duration of the trace operation.
     */
    using GCVisitor = void (*)(const GCObject* object, void* context);

    /**
     * @brief Base class for objects whose references participate in tracing GC.
     *
     * Managed objects keep their heap state alive, while the heap registry keeps
     * only weak object references. This avoids making the registry itself a root.
     */
    class GCObject
    {
    public:
        GCObject() = default;
        GCObject(const GCObject&) = delete;
        GCObject& operator=(const GCObject&) = delete;
        GCObject(GCObject&&) = delete;
        GCObject& operator=(GCObject&&) = delete;
        virtual ~GCObject() = default;

        /**
         * @brief Reports all strong managed-object references owned by this object.
         * @param visitor Callback that receives each referenced managed object.
         * @param context Opaque caller-owned visitor context.
         */
        virtual void trace(GCVisitor visitor, void* context) const = 0;

        /**
         * @brief Releases all references owned by an unreachable object.
         *
         * This operation is called only after the collector has proved that the
         * object is not reachable from an external root.
         */
        virtual void clearReferences() noexcept = 0;

    private:
        std::shared_ptr<ManagedHeapState> heapState_;

        friend class ManagedHeap;
    };

    /** @brief Statistics returned by one explicit garbage-collection cycle. */
    struct GarbageCollectionStats final
    {
        /** @brief Number of registered, live objects before collection. */
        std::size_t objectsBefore = 0;
        /** @brief Number of objects identified as external roots. */
        std::size_t roots = 0;
        /** @brief Number of objects reachable from roots, including roots. */
        std::size_t reachable = 0;
        /** @brief Number of unreachable objects whose references were cleared. */
        std::size_t objectsCleared = 0;
        /** @brief Number of objects whose shared ownership expired after sweeping. */
        std::size_t objectsReclaimed = 0;
        /** @brief Number of registered live objects remaining after collection. */
        std::size_t objectsAfter = 0;
    };

    /**
     * @brief Allocates and explicitly collects managed runtime objects.
     *
     * The initial collector uses shared ownership for compatibility with the
     * current Value API. It detects roots by subtracting traced heap-to-heap
     * references from each object's shared_ptr use count, then marks reachable
     * objects and clears references held by unreachable objects. Untraced C++
     * captures are treated conservatively as roots.
     *
     * The collector is single-threaded. Call collect() only at VM safepoints,
     * never while object graphs are being mutated by another thread.
     */
    class ManagedHeap final
    {
    public:
        ManagedHeap();
        ManagedHeap(const ManagedHeap&) = delete;
        ManagedHeap& operator=(const ManagedHeap&) = delete;
        ManagedHeap(ManagedHeap&&) noexcept = default;
        ManagedHeap& operator=(ManagedHeap&&) noexcept = default;
        ~ManagedHeap() = default;

        /**
         * @brief Allocates and registers a managed object.
         * @tparam T Concrete GCObject-derived type.
         * @tparam Arguments Constructor argument types.
         * @param arguments Arguments forwarded to the object constructor.
         * @return Shared handle to the newly registered object.
         */
        template<typename T, typename... Arguments>
        [[nodiscard]] std::shared_ptr<T> make(Arguments&&... arguments)
        {
            static_assert(std::is_base_of_v<GCObject, T>,
                "ManagedHeap::make requires a GCObject-derived type.");

            std::shared_ptr<T> object = std::make_shared<T>(
                std::forward<Arguments>(arguments)...);
            object->heapState_ = state_;
            registerObject(object);
            return object;
        }

        /**
         * @brief Collects unreachable managed objects and breaks their cycles.
         *
         * The collector is conservative around references hidden inside native
         * callback captures: those references appear as external roots and may
         * retain otherwise unreachable objects. This prevents premature frees.
         *
         * @return Counts describing the completed collection cycle.
         */
        [[nodiscard]] GarbageCollectionStats collect();

        /** @brief Returns the number of registered objects that are still alive. */
        [[nodiscard]] std::size_t objectCount() const noexcept;

    private:
        std::shared_ptr<ManagedHeapState> state_;

        void registerObject(const std::shared_ptr<GCObject>& object);
    };
}
