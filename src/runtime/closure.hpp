#pragma once

#include <memory>
#include <vector>

#include <runtime/managed_heap.hpp>
#include <runtime/value.hpp>

namespace lunara::compiler
{
    struct FunctionPrototype;
}

namespace lunara::runtime
{
    struct UpvalueCell;

    /**
     * @brief A bytecode function and the shared cells supplying its upvalues.
     *
     * The concrete FunctionPrototype and UpvalueCell definitions belong to the
     * compiler and VM implementation respectively. This declaration exposes
     * only the managed-object relationship needed by runtime Values and GC.
     */
    struct Closure final : GCObject
    {
        std::shared_ptr<const compiler::FunctionPrototype> prototype;
        std::vector<std::shared_ptr<UpvalueCell>> upvalues;

        /** @brief Traces the upvalue cells retained by this closure. */
        void trace(GCVisitor visitor, void* context) const override;
        /** @brief Releases the prototype and upvalue cells during sweeping. */
        void clearReferences() noexcept override;
    };
}
