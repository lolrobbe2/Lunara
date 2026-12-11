#pragma once

#include <memory>

namespace lunara::runtime
{
    struct Table;
}

namespace lunara::libraries
{
    class LibraryContext;

    /**
     * @brief Installs Lua 5.3+ binary string packing functions.
     *
     * Implements fixed-width integers, floating-point values, padding,
     * alignment, fixed strings, zero-terminated strings, and length-prefixed
     * strings for string.pack, string.packsize, and string.unpack.
     */
    void installStringPackFunctions(LibraryContext& context,
        const std::shared_ptr<runtime::Table>& library);
}
