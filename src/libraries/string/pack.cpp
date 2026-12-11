#include <libraries/string/pack.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <libraries/library_api.hpp>
#include <libraries/library_internal.hpp>

namespace lunara::libraries
{
    namespace
    {
        using runtime::Value;

        enum class PackKind : std::uint8_t
        {
            SignedInteger,
            UnsignedInteger,
            Float,
            Double,
            FixedString,
            ZeroString,
            LengthString,
            Padding,
            Alignment
        };

        struct PackOperation final
        {
            PackKind kind = PackKind::Padding;
            std::size_t size = 0;
            std::size_t alignment = 1;
        };

        struct PackFormat final
        {
            std::vector<PackOperation> operations;
            bool littleEndian = std::endian::native == std::endian::little;
            std::size_t maximumAlignment = 1;
            bool variableSize = false;
        };

        [[nodiscard]] std::size_t readSize(std::string_view format, std::size_t& position,
            std::size_t fallback, std::string_view function, std::size_t maximum = 8U)
        {
            if (position >= format.size() || format[position] != '[')
            {
                return fallback;
            }
            ++position;
            const std::size_t start = position;
            std::size_t value = 0;
            while (position < format.size() && format[position] >= '0' && format[position] <= '9')
            {
                const std::size_t digit = static_cast<std::size_t>(format[position] - '0');
                if (value > (std::numeric_limits<std::size_t>::max() - digit) / 10U)
                {
                    throw std::runtime_error(std::string(function) + ": format size is too large");
                }
                value = value * 10U + digit;
                ++position;
            }
            if (start == position || position >= format.size() || format[position] != ']')
            {
                throw std::runtime_error(std::string(function) + ": malformed size in format string");
            }
            ++position;
            if (value == 0U || value > maximum)
            {
                throw std::runtime_error(std::string(function) + ": size is outside the supported range");
            }
            return value;
        }

        [[nodiscard]] PackOperation parseOperation(std::string_view format,
            std::size_t& position, std::size_t maximumAlignment, std::string_view function)
        {
            if (position >= format.size())
            {
                throw std::runtime_error(std::string(function) + ": incomplete format option");
            }
            const char code = format[position++];
            PackOperation operation;
            switch (code)
            {
                case 'b': operation = { PackKind::SignedInteger, 1U, 1U }; break;
                case 'B': operation = { PackKind::UnsignedInteger, 1U, 1U }; break;
                case 'h': operation = { PackKind::SignedInteger, 2U, 2U }; break;
                case 'H': operation = { PackKind::UnsignedInteger, 2U, 2U }; break;
                case 'l': operation = { PackKind::SignedInteger, sizeof(long), sizeof(long) }; break;
                case 'L': operation = { PackKind::UnsignedInteger, sizeof(unsigned long), sizeof(unsigned long) }; break;
                case 'j': operation = { PackKind::SignedInteger, sizeof(std::int64_t), alignof(std::int64_t) }; break;
                case 'J': operation = { PackKind::UnsignedInteger, sizeof(std::uint64_t), alignof(std::uint64_t) }; break;
                case 'T': operation = { PackKind::UnsignedInteger, sizeof(std::size_t), alignof(std::size_t) }; break;
                case 'i':
                {
                    const std::size_t width = readSize(format, position, sizeof(int), function);
                    operation = { PackKind::SignedInteger, width,
                        std::min(width, maximumAlignment) };
                    break;
                }
                case 'I':
                {
                    const std::size_t width = readSize(format, position, sizeof(unsigned int), function);
                    operation = { PackKind::UnsignedInteger, width,
                        std::min(width, maximumAlignment) };
                    break;
                }
                case 'n': operation = { PackKind::Double, sizeof(double), alignof(double) }; break;
                case 'f': operation = { PackKind::Float, sizeof(float), alignof(float) }; break;
                case 'd': operation = { PackKind::Double, sizeof(double), alignof(double) }; break;
                case 'x': operation = { PackKind::Padding, 1U, 1U }; break;
                case 'z': operation = { PackKind::ZeroString, 0U, 1U }; break;
                case 's':
                {
                    const std::size_t width = readSize(format, position, sizeof(std::size_t), function);
                    operation = { PackKind::LengthString, width,
                        std::min(width, maximumAlignment) };
                    break;
                }
                case 'c': operation = { PackKind::FixedString,
                    readSize(format, position, 0U, function, 16U * 1024U * 1024U), 1U }; break;
                default:
                    throw std::runtime_error(std::string(function) + ": invalid format option '" + code + "'");
            }
            if (operation.size > 8U && operation.kind != PackKind::FixedString
                && operation.kind != PackKind::ZeroString && operation.kind != PackKind::LengthString)
            {
                throw std::runtime_error(std::string(function) + ": unsupported integer width");
            }
            operation.alignment = std::max<std::size_t>(1U,
                std::min(operation.alignment, maximumAlignment));
            return operation;
        }

        [[nodiscard]] PackFormat parseFormat(std::string_view text, std::string_view function)
        {
            PackFormat result;
            std::size_t position = 0;
            while (position < text.size())
            {
                const char code = text[position];
                if (code == '<')
                {
                    result.littleEndian = true;
                    ++position;
                }
                else if (code == '>')
                {
                    result.littleEndian = false;
                    ++position;
                }
                else if (code == '=')
                {
                    result.littleEndian = std::endian::native == std::endian::little;
                    ++position;
                }
                else if (code == '!')
                {
                    ++position;
                    std::size_t alignment = 1U;
                    if (position < text.size() && text[position] >= '0' && text[position] <= '9')
                    {
                        alignment = 0U;
                        while (position < text.size() && text[position] >= '0' && text[position] <= '9')
                        {
                            const std::size_t digit = static_cast<std::size_t>(text[position] - '0');
                            if (alignment > (8U - digit) / 10U)
                            {
                                throw std::runtime_error(std::string(function) + ": invalid maximum alignment");
                            }
                            alignment = alignment * 10U + digit;
                            ++position;
                        }
                        if (alignment == 0U || alignment > 8U)
                        {
                            throw std::runtime_error(std::string(function) + ": maximum alignment must be between 1 and 8");
                        }
                    }
                    result.maximumAlignment = alignment;
                }
                else if (code == 'X')
                {
                    ++position;
                    std::size_t lookahead = position;
                    const PackOperation next = parseOperation(text, lookahead,
                        result.maximumAlignment, function);
                    result.operations.push_back({ PackKind::Alignment, 0U, next.alignment });
                }
                else
                {
                    const std::size_t optionStart = position;
                    PackOperation operation = parseOperation(text, position,
                        result.maximumAlignment, function);
                    if (text[optionStart] == 'c' && operation.size == 0U)
                    {
                        throw std::runtime_error(std::string(function) + ": c option requires an explicit size");
                    }
                    if (operation.kind == PackKind::ZeroString || operation.kind == PackKind::LengthString)
                    {
                        result.variableSize = true;
                    }
                    result.operations.push_back(operation);
                }
            }
            return result;
        }

        [[nodiscard]] std::size_t alignPosition(std::size_t position, std::size_t alignment) noexcept
        {
            if (alignment <= 1U) return position;
            const std::size_t remainder = position % alignment;
            return remainder == 0U ? position : position + alignment - remainder;
        }

        void appendUnsigned(std::string& output, std::uint64_t value,
            std::size_t size, bool littleEndian)
        {
            for (std::size_t index = 0; index < size; ++index)
            {
                const std::size_t shiftIndex = littleEndian ? index : size - index - 1U;
                output.push_back(static_cast<char>((value >> (shiftIndex * 8U)) & 0xFFU));
            }
        }

        [[nodiscard]] std::uint64_t readUnsigned(std::string_view input,
            std::size_t position, std::size_t size, bool littleEndian)
        {
            if (position > input.size() || size > input.size() - position)
            {
                throw std::runtime_error("string.unpack: data string too short");
            }
            std::uint64_t value = 0;
            for (std::size_t index = 0; index < size; ++index)
            {
                const std::size_t shiftIndex = littleEndian ? index : size - index - 1U;
                value |= static_cast<std::uint64_t>(static_cast<unsigned char>(input[position + index]))
                    << (shiftIndex * 8U);
            }
            return value;
        }

        void appendInteger(std::string& output, const Value& value,
            const PackOperation& operation, bool littleEndian, bool isSigned,
            runtime::LuaVersion version, std::string_view function)
        {
            const std::optional<std::int64_t> integer = runtime::NumericSemantics(version).toInteger(value);
            if (!integer.has_value())
            {
                throw std::runtime_error(std::string(function) + ": integer value expected");
            }
            const std::size_t bits = operation.size * 8U;
            std::uint64_t encoded = static_cast<std::uint64_t>(*integer);
            if (operation.size < sizeof(std::uint64_t))
            {
                const std::uint64_t maximum = (std::uint64_t{1} << bits) - 1U;
                if (isSigned)
                {
                    const std::int64_t minimumSigned = -(std::int64_t{1} << (bits - 1U));
                    const std::int64_t maximumSigned = (std::int64_t{1} << (bits - 1U)) - 1;
                    if (*integer < minimumSigned || *integer > maximumSigned)
                    {
                        throw std::runtime_error(std::string(function) + ": integer does not fit the format field");
                    }
                }
                else if (*integer < 0 || static_cast<std::uint64_t>(*integer) > maximum)
                {
                    throw std::runtime_error(std::string(function) + ": integer does not fit the format field");
                }
                encoded &= maximum;
            }
            appendUnsigned(output, encoded, operation.size, littleEndian);
        }

        [[nodiscard]] std::int64_t decodeInteger(std::uint64_t value,
            std::size_t size, bool isSigned)
        {
            if (isSigned && size < sizeof(std::uint64_t))
            {
                const unsigned bits = static_cast<unsigned>(size * 8U);
                const std::uint64_t signBit = std::uint64_t{1} << (bits - 1U);
                if ((value & signBit) != 0U)
                {
                    value |= (~std::uint64_t{0}) << bits;
                }
            }
            return std::bit_cast<std::int64_t>(value);
        }

        [[nodiscard]] std::vector<Value> packValues(const PackFormat& format,
            std::span<const Value> args, runtime::LuaVersion version,
            std::size_t maximumBytes)
        {
            std::string output;
            std::size_t argumentIndex = 0;
            for (const PackOperation& operation : format.operations)
            {
                const std::size_t aligned = alignPosition(output.size(), operation.alignment);
                if (aligned > maximumBytes) throw std::runtime_error("string.pack: result exceeds configured size limit");
                output.resize(aligned, '\0');
                if (operation.kind == PackKind::Padding)
                {
                    if (output.size() == maximumBytes) throw std::runtime_error("string.pack: result exceeds configured size limit");
                    output.push_back('\0');
                    continue;
                }
                if (operation.kind == PackKind::Alignment) continue;
                if (argumentIndex >= args.size()) throw std::runtime_error("string.pack: missing value for format option");
                const Value& value = args[argumentIndex++];
                switch (operation.kind)
                {
                    case PackKind::SignedInteger:
                        appendInteger(output, value, operation, format.littleEndian, true, version, "string.pack");
                        break;
                    case PackKind::UnsignedInteger:
                        appendInteger(output, value, operation, format.littleEndian, false, version, "string.pack");
                        break;
                    case PackKind::Float:
                    {
                        const float number = static_cast<float>(detail::requireNumber(
                            std::span<const Value>(&value, 1U), 0, version, "string.pack"));
                        std::uint32_t bits = 0;
                        std::memcpy(&bits, &number, sizeof(bits));
                        appendUnsigned(output, bits, sizeof(bits), format.littleEndian);
                        break;
                    }
                    case PackKind::Double:
                    {
                        const double number = detail::requireNumber(
                            std::span<const Value>(&value, 1U), 0, version, "string.pack");
                        std::uint64_t bits = 0;
                        std::memcpy(&bits, &number, sizeof(bits));
                        appendUnsigned(output, bits, sizeof(bits), format.littleEndian);
                        break;
                    }
                    case PackKind::FixedString:
                    {
                        const std::string& text = detail::requireString(
                            std::span<const Value>(&value, 1U), 0, "string.pack");
                        if (text.size() != operation.size)
                        {
                            throw std::runtime_error("string.pack: fixed string has incorrect length");
                        }
                        output += text;
                        break;
                    }
                    case PackKind::ZeroString:
                    {
                        const std::string& text = detail::requireString(
                            std::span<const Value>(&value, 1U), 0, "string.pack");
                        if (text.find('\0') != std::string::npos)
                        {
                            throw std::runtime_error("string.pack: zero-terminated string contains a zero byte");
                        }
                        output += text;
                        output.push_back('\0');
                        break;
                    }
                    case PackKind::LengthString:
                    {
                        const std::string& text = detail::requireString(
                            std::span<const Value>(&value, 1U), 0, "string.pack");
                        const std::uint64_t maximum = operation.size == 8U
                            ? std::numeric_limits<std::uint64_t>::max()
                            : (std::uint64_t{1} << (operation.size * 8U)) - 1U;
                        if (text.size() > maximum)
                        {
                            throw std::runtime_error("string.pack: string is too long for length prefix");
                        }
                        appendUnsigned(output, static_cast<std::uint64_t>(text.size()),
                            operation.size, format.littleEndian);
                        output += text;
                        break;
                    }
                    case PackKind::Padding:
                    case PackKind::Alignment:
                        break;
                }
                if (output.size() > maximumBytes)
                {
                    throw std::runtime_error("string.pack: result exceeds configured size limit");
                }
            }
            if (argumentIndex != args.size())
            {
                throw std::runtime_error("string.pack: too many values for format string");
            }
            return { Value(std::move(output)) };
        }
    }

    void installStringPackFunctions(LibraryContext& context,
        const std::shared_ptr<runtime::Table>& library)
    {
        context.addFunction(library, "pack", [context](std::span<const Value> args)
        {
            if (args.empty()) throw std::runtime_error("string.pack: format string expected");
            const std::string& formatText = detail::requireString(args, 0, "string.pack");
            const PackFormat format = parseFormat(formatText, "string.pack");
            const std::vector<Value> result = packValues(format, args.subspan(1),
                context.version(), context.options().maximumStringBytes);
            return result;
        }, runtime::LuaVersion::Lua53);

        context.addFunction(library, "packsize", [context](std::span<const Value> args)
        {
            const std::string& formatText = detail::requireString(args, 0, "string.packsize");
            const PackFormat format = parseFormat(formatText, "string.packsize");
            if (format.variableSize)
            {
                throw std::runtime_error("string.packsize: format has a variable size");
            }
            std::size_t size = 0;
            for (const PackOperation& operation : format.operations)
            {
                size = alignPosition(size, operation.alignment);
                if (operation.kind == PackKind::Padding) ++size;
                else size += operation.size;
            }
            if (size > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max()))
            {
                throw std::runtime_error("string.packsize: format is too large");
            }
            return std::vector<Value>{ Value(static_cast<std::int64_t>(size)) };
        }, runtime::LuaVersion::Lua53);

        context.addFunction(library, "unpack", [context](std::span<const Value> args)
        {
            const std::string& formatText = detail::requireString(args, 0, "string.unpack");
            const std::string& bytes = detail::requireString(args, 1, "string.unpack");
            const PackFormat format = parseFormat(formatText, "string.unpack");
            const std::int64_t start = args.size() > 2U
                ? detail::requireInteger(args, 2, context.version(), "string.unpack") : 1;
            if (start < 1 || static_cast<std::uint64_t>(start) > bytes.size() + 1U)
            {
                throw std::runtime_error("string.unpack: initial position out of string");
            }
            std::size_t position = static_cast<std::size_t>(start - 1);
            std::vector<Value> result;
            for (const PackOperation& operation : format.operations)
            {
                position = alignPosition(position, operation.alignment);
                if (operation.kind == PackKind::Padding)
                {
                    if (position >= bytes.size()) throw std::runtime_error("string.unpack: data string too short");
                    ++position;
                    continue;
                }
                if (operation.kind == PackKind::Alignment) continue;
                switch (operation.kind)
                {
                    case PackKind::SignedInteger:
                    case PackKind::UnsignedInteger:
                    {
                        const std::uint64_t raw = readUnsigned(bytes, position,
                            operation.size, format.littleEndian);
                        const bool isSigned = operation.kind == PackKind::SignedInteger;
                        result.emplace_back(runtime::NumericSemantics(context.version()).normalize(
                            Value(decodeInteger(raw, operation.size, isSigned))));
                        position += operation.size;
                        break;
                    }
                    case PackKind::Float:
                    {
                        const std::uint32_t bits = static_cast<std::uint32_t>(readUnsigned(
                            bytes, position, sizeof(std::uint32_t), format.littleEndian));
                        float number = 0.0F;
                        std::memcpy(&number, &bits, sizeof(number));
                        result.emplace_back(Value(static_cast<double>(number)));
                        position += sizeof(std::uint32_t);
                        break;
                    }
                    case PackKind::Double:
                    {
                        const std::uint64_t bits = readUnsigned(bytes, position,
                            sizeof(std::uint64_t), format.littleEndian);
                        double number = 0.0;
                        std::memcpy(&number, &bits, sizeof(number));
                        result.emplace_back(Value(number));
                        position += sizeof(std::uint64_t);
                        break;
                    }
                    case PackKind::FixedString:
                    {
                        if (position > bytes.size() || operation.size > bytes.size() - position)
                            throw std::runtime_error("string.unpack: data string too short");
                        result.emplace_back(bytes.substr(position, operation.size));
                        position += operation.size;
                        break;
                    }
                    case PackKind::ZeroString:
                    {
                        const std::size_t end = bytes.find('\0', position);
                        if (end == std::string::npos) throw std::runtime_error("string.unpack: zero terminator not found");
                        result.emplace_back(bytes.substr(position, end - position));
                        position = end + 1U;
                        break;
                    }
                    case PackKind::LengthString:
                    {
                        const std::uint64_t length = readUnsigned(bytes, position,
                            operation.size, format.littleEndian);
                        position += operation.size;
                        if (length > bytes.size() - std::min(position, bytes.size()))
                            throw std::runtime_error("string.unpack: data string too short");
                        result.emplace_back(bytes.substr(position, static_cast<std::size_t>(length)));
                        position += static_cast<std::size_t>(length);
                        break;
                    }
                    case PackKind::Padding:
                    case PackKind::Alignment:
                        break;
                }
            }
            result.emplace_back(static_cast<std::int64_t>(position + 1U));
            return result;
        }, runtime::LuaVersion::Lua53);
    }
}
