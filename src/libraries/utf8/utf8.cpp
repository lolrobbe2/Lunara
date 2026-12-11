#include <libraries/utf8/utf8.hpp>

#include <memory>
#include <string>

#include <libraries/library_internal.hpp>

namespace lunara::libraries
{
    namespace
    {
        using runtime::Value;

        struct Decoded final
        {
            std::uint32_t codepoint = 0;
            std::size_t length = 0;
        };

        [[nodiscard]] std::optional<Decoded> decodeAt(std::string_view text,
            std::size_t offset, bool lax)
        {
            if (offset >= text.size()) return std::nullopt;
            const auto byte = [&](std::size_t index)
            {
                return static_cast<unsigned char>(text[index]);
            };
            const unsigned char first = byte(offset);
            if (first <= 0x7FU) return Decoded{ first, 1U };

            std::size_t length = 0;
            std::uint32_t codepoint = 0;
            std::uint32_t minimum = 0;
            if (first >= 0xC2U && first <= 0xDFU)
            {
                length = 2U; codepoint = first & 0x1FU; minimum = 0x80U;
            }
            else if (first >= 0xE0U && first <= 0xEFU)
            {
                length = 3U; codepoint = first & 0x0FU; minimum = 0x800U;
            }
            else if (first >= 0xF0U && first <= 0xF7U)
            {
                length = 4U; codepoint = first & 0x07U; minimum = 0x10000U;
            }
            else if (lax && first >= 0xF8U && first <= 0xFBU)
            {
                length = 5U; codepoint = first & 0x03U; minimum = 0x200000U;
            }
            else if (lax && first >= 0xFCU && first <= 0xFDU)
            {
                length = 6U; codepoint = first & 0x01U; minimum = 0x4000000U;
            }
            else
            {
                return std::nullopt;
            }
            if (offset + length > text.size()) return std::nullopt;
            for (std::size_t index = 1U; index < length; ++index)
            {
                const unsigned char continuation = byte(offset + index);
                if ((continuation & 0xC0U) != 0x80U) return std::nullopt;
                codepoint = (codepoint << 6U) | (continuation & 0x3FU);
            }
            if (codepoint < minimum || codepoint > 0x7FFFFFFFU) return std::nullopt;
            if (!lax && (codepoint > 0x10FFFFU
                || (codepoint >= 0xD800U && codepoint <= 0xDFFFU)))
            {
                return std::nullopt;
            }
            return Decoded{ codepoint, length };
        }

        [[nodiscard]] std::string encode(std::uint32_t codepoint)
        {
            std::string result;
            if (codepoint <= 0x7FU)
            {
                result.push_back(static_cast<char>(codepoint));
            }
            else if (codepoint <= 0x7FFU)
            {
                result.push_back(static_cast<char>(0xC0U | (codepoint >> 6U)));
                result.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
            }
            else if (codepoint <= 0xFFFFU)
            {
                result.push_back(static_cast<char>(0xE0U | (codepoint >> 12U)));
                result.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
                result.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
            }
            else if (codepoint <= 0x1FFFFFU)
            {
                result.push_back(static_cast<char>(0xF0U | (codepoint >> 18U)));
                result.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3FU)));
                result.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
                result.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
            }
            else if (codepoint <= 0x3FFFFFFU)
            {
                result.push_back(static_cast<char>(0xF8U | (codepoint >> 24U)));
                result.push_back(static_cast<char>(0x80U | ((codepoint >> 18U) & 0x3FU)));
                result.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3FU)));
                result.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
                result.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
            }
            else
            {
                result.push_back(static_cast<char>(0xFCU | (codepoint >> 30U)));
                result.push_back(static_cast<char>(0x80U | ((codepoint >> 24U) & 0x3FU)));
                result.push_back(static_cast<char>(0x80U | ((codepoint >> 18U) & 0x3FU)));
                result.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3FU)));
                result.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
                result.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
            }
            return result;
        }

        [[nodiscard]] bool laxArgument(std::span<const Value> args, std::size_t index,
            runtime::LuaVersion version)
        {
            return runtime::isAtLeast(version, runtime::LuaVersion::Lua55)
                && index < args.size() && runtime::isTruthy(args[index]);
        }
    }

    void installUtf8Library(LibraryContext& context)
    {
        runtime::TablePtr library = context.createTable();
        (void)library->rawSet(Value("charpattern"), Value("[\\0-\\x7F\\xC2-\\xFD][\\x80-\\xBF]*"));

        context.addFunction(library, "char", [context](std::span<const Value> args)
        {
            std::string result;
            for (const Value& value : args)
            {
                const std::optional<std::int64_t> integer = runtime::NumericSemantics(context.version()).toInteger(value);
                if (!integer.has_value() || *integer < 0 || *integer > 0x7FFFFFFFLL)
                {
                    throw std::runtime_error("utf8.char: value out of range");
                }
                const std::uint32_t codepoint = static_cast<std::uint32_t>(*integer);
                if (!runtime::isAtLeast(context.version(), runtime::LuaVersion::Lua55)
                    && (codepoint > 0x10FFFFU || (codepoint >= 0xD800U && codepoint <= 0xDFFFU)))
                {
                    throw std::runtime_error("utf8.char: value out of Unicode range");
                }
                result += encode(codepoint);
                detail::checkResultSize(result.size(), context.options(), "utf8.char");
            }
            return std::vector<Value>{ Value(std::move(result)) };
        }, runtime::LuaVersion::Lua53);

        context.addFunction(library, "codepoint", [context](std::span<const Value> args)
        {
            const std::string& text = detail::requireString(args, 0, "utf8.codepoint");
            const std::int64_t length = static_cast<std::int64_t>(text.size());
            const std::int64_t firstArg = args.size() > 1U
                ? detail::requireInteger(args, 1, context.version(), "utf8.codepoint") : 1;
            const std::int64_t lastArg = args.size() > 2U
                ? detail::requireInteger(args, 2, context.version(), "utf8.codepoint") : firstArg;
            const bool lax = laxArgument(args, 3U, context.version());
            std::int64_t first = firstArg < 0 ? length + firstArg + 1 : firstArg;
            std::int64_t last = lastArg < 0 ? length + lastArg + 1 : lastArg;
            if (first < 1 || last < first || last > length)
            {
                if (first > length && first == last + 1) return std::vector<Value>{};
                throw std::runtime_error("utf8.codepoint: position out of range");
            }
            std::vector<Value> values;
            std::size_t offset = static_cast<std::size_t>(first - 1);
            while (offset < static_cast<std::size_t>(last))
            {
                const std::optional<Decoded> decoded = decodeAt(text, offset, lax);
                if (!decoded.has_value() || offset + decoded->length > static_cast<std::size_t>(last))
                {
                    throw std::runtime_error("utf8.codepoint: invalid UTF-8 code");
                }
                values.emplace_back(static_cast<std::int64_t>(decoded->codepoint));
                offset += decoded->length;
            }
            return values;
        }, runtime::LuaVersion::Lua53);

        context.addFunction(library, "len", [context](std::span<const Value> args)
        {
            const std::string& text = detail::requireString(args, 0, "utf8.len");
            const std::int64_t length = static_cast<std::int64_t>(text.size());
            const std::int64_t firstArg = args.size() > 1U
                ? detail::requireInteger(args, 1, context.version(), "utf8.len") : 1;
            const std::int64_t lastArg = args.size() > 2U
                ? detail::requireInteger(args, 2, context.version(), "utf8.len") : -1;
            const bool lax = laxArgument(args, 3U, context.version());
            std::int64_t first = firstArg < 0 ? length + firstArg + 1 : firstArg;
            std::int64_t last = lastArg < 0 ? length + lastArg + 1 : lastArg;
            if (first < 1 || first > length + 1 || last < 0 || last > length)
            {
                return std::vector<Value>{ Value::nil(), Value(firstArg) };
            }
            if (last < first) return std::vector<Value>{ Value(std::int64_t{0}) };
            std::size_t offset = static_cast<std::size_t>(first - 1);
            std::int64_t count = 0;
            while (offset < static_cast<std::size_t>(last))
            {
                const std::optional<Decoded> decoded = decodeAt(text, offset, lax);
                if (!decoded.has_value() || offset + decoded->length > static_cast<std::size_t>(last))
                {
                    return std::vector<Value>{ Value::nil(), Value(static_cast<std::int64_t>(offset + 1U)) };
                }
                offset += decoded->length;
                ++count;
            }
            return std::vector<Value>{ Value(count) };
        }, runtime::LuaVersion::Lua53);

        context.addFunction(library, "offset", [context](std::span<const Value> args)
        {
            const std::string& text = detail::requireString(args, 0, "utf8.offset");
            const std::int64_t count = detail::requireInteger(args, 1, context.version(), "utf8.offset");
            const std::int64_t length = static_cast<std::int64_t>(text.size());
            std::int64_t position = args.size() > 2U
                ? detail::requireInteger(args, 2, context.version(), "utf8.offset")
                : (count >= 0 ? 1 : length + 1);
            if (position < 0) position = length + position + 1;
            if (position < 1 || position > length + 1)
            {
                return std::vector<Value>{ Value::nil() };
            }
            if (count == 0)
            {
                std::size_t byte = static_cast<std::size_t>(position - 1);
                while (byte > 0U && (static_cast<unsigned char>(text[byte]) & 0xC0U) == 0x80U) --byte;
                return std::vector<Value>{ Value(static_cast<std::int64_t>(byte + 1U)) };
            }
            std::size_t offset = static_cast<std::size_t>(position - 1);
            if (count > 0)
            {
                for (std::int64_t step = 0; step < count; ++step)
                {
                    if (offset >= text.size())
                    {
                        if (step + 1 == count && offset == text.size())
                        {
                            return std::vector<Value>{ Value(static_cast<std::int64_t>(offset + 1U)) };
                        }
                        return std::vector<Value>{ Value::nil() };
                    }
                    const std::optional<Decoded> decoded = decodeAt(text, offset,
                        runtime::isAtLeast(context.version(), runtime::LuaVersion::Lua55));
                    if (!decoded.has_value()) throw std::runtime_error("utf8.offset: invalid UTF-8 code");
                    offset += decoded->length;
                }
            }
            else
            {
                for (std::int64_t step = 0; step > count; --step)
                {
                    if (offset == 0U) return std::vector<Value>{ Value::nil() };
                    --offset;
                    while (offset > 0U && (static_cast<unsigned char>(text[offset]) & 0xC0U) == 0x80U) --offset;
                }
            }
            return std::vector<Value>{ Value(static_cast<std::int64_t>(offset + 1U)) };
        }, runtime::LuaVersion::Lua53);

        context.addFunction(library, "codes", [context](std::span<const Value> args)
        {
            const std::string text = detail::requireString(args, 0, "utf8.codes");
            const bool lax = laxArgument(args, 1U, context.version());
            struct State final { std::string text; std::size_t offset = 0; bool lax = false; };
            const auto state = std::make_shared<State>(State{ text, 0U, lax });
            Value iterator = context.makeFunction("utf8.codes iterator", [state](std::span<const Value>)
            {
                if (state->offset >= state->text.size()) return std::vector<Value>{};
                const std::size_t start = state->offset;
                const std::optional<Decoded> decoded = decodeAt(state->text, start, state->lax);
                if (!decoded.has_value()) throw std::runtime_error("utf8.codes: invalid UTF-8 code");
                state->offset += decoded->length;
                return std::vector<Value>{ Value(static_cast<std::int64_t>(start + 1U)),
                    Value(static_cast<std::int64_t>(decoded->codepoint)) };
            });
            return std::vector<Value>{ std::move(iterator), Value(text), Value(std::int64_t{0}) };
        }, runtime::LuaVersion::Lua53);

        context.installModule("utf8", library);
    }
}
