#include <libraries/string/string.hpp>

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <regex>
#include <sstream>

#include <libraries/library_internal.hpp>
#include <libraries/string/pack.hpp>

namespace lunara::libraries
{
    namespace
    {
        using runtime::Value;

        struct Pattern final
        {
            std::regex expression;
            bool anchored = false;
        };

        [[nodiscard]] std::string escapeRegexCharacter(char character)
        {
            constexpr std::string_view special = R"(\.^$|()[]{}*+?)";
            if (special.find(character) != std::string_view::npos)
            {
                return std::string("\\") + character;
            }
            return std::string(1U, character);
        }

        [[nodiscard]] std::string luaClass(std::string_view code)
        {
            if (code == "a") return "A-Za-z";
            if (code == "c") return "\\x00-\\x1F\\x7F";
            if (code == "d") return "0-9";
            if (code == "g") return "!-~";
            if (code == "l") return "a-z";
            if (code == "p") return R"(\[\]{}()<>.,;:!?@#$%^&*_+=|\\/`~"'-)";
            if (code == "s") return "\\t\\n\\v\\f\\r ";
            if (code == "u") return "A-Z";
            if (code == "w") return "A-Za-z0-9";
            if (code == "x") return "A-Fa-f0-9";
            if (code == "z") return "\\x00";
            if (code == "A") return "^A-Za-z";
            if (code == "C") return "^\\x00-\\x1F\\x7F";
            if (code == "D") return "^0-9";
            if (code == "G") return "^!-~";
            if (code == "L") return "^a-z";
            if (code == "P") return "^A-Za-z0-9";
            if (code == "S") return "^\\t\\n\\v\\f\\r ";
            if (code == "U") return "^A-Z";
            if (code == "W") return "^A-Za-z0-9";
            if (code == "X") return "^A-Fa-f0-9";
            if (code == "Z") return "^\\x00";
            return {};
        }

        [[nodiscard]] Pattern compileLuaPattern(std::string_view pattern)
        {
            std::string translated;
            translated.reserve(pattern.size() * 2U);
            bool inClass = false;
            bool firstClassCharacter = false;
            bool anchored = false;
            for (std::size_t index = 0; index < pattern.size(); ++index)
            {
                const char character = pattern[index];
                if (index == 0U && character == '^')
                {
                    anchored = true;
                    translated.push_back('^');
                    continue;
                }
                if (character == '[')
                {
                    inClass = true;
                    firstClassCharacter = true;
                    translated.push_back('[');
                    if (index + 1U < pattern.size() && pattern[index + 1U] == '^')
                    {
                        translated.push_back('^');
                        ++index;
                    }
                    continue;
                }
                if (character == ']' && inClass)
                {
                    inClass = false;
                    translated.push_back(']');
                    continue;
                }
                if (character == '%' && index + 1U < pattern.size())
                {
                    const char escaped = pattern[++index];
                    if (escaped == 'b' || escaped == 'f')
                    {
                        throw std::runtime_error("string pattern: %b and %f are not supported yet");
                    }
                    if (escaped >= '1' && escaped <= '9')
                    {
                        translated.push_back('\\');
                        translated.push_back(escaped);
                        continue;
                    }
                    const std::string characterClass = luaClass(std::string_view(&escaped, 1U));
                    if (!characterClass.empty())
                    {
                        if (!inClass)
                        {
                            translated.push_back('[');
                            translated += characterClass;
                            translated.push_back(']');
                        }
                        else
                        {
                            translated += characterClass;
                        }
                        firstClassCharacter = false;
                        continue;
                    }
                    translated += escapeRegexCharacter(escaped);
                    firstClassCharacter = false;
                    continue;
                }
                if (!inClass && character == '-')
                {
                    translated += "*?";
                    continue;
                }
                if (inClass && character == '^' && firstClassCharacter)
                {
                    translated.push_back('^');
                    firstClassCharacter = false;
                    continue;
                }
                if (!inClass && character == '$' && index + 1U == pattern.size())
                {
                    translated.push_back('$');
                    continue;
                }
                if (inClass)
                {
                    translated.push_back(character);
                    firstClassCharacter = false;
                }
                else if (character == '.' || character == '*' || character == '+'
                    || character == '?' || character == '(' || character == ')'
                    || character == '$' || character == '|')
                {
                    translated.push_back(character);
                }
                else
                {
                    translated += escapeRegexCharacter(character);
                }
            }
            return Pattern{ std::regex(translated, std::regex::ECMAScript), anchored };
        }

        [[nodiscard]] std::size_t startOffset(std::int64_t index, std::size_t length) noexcept
        {
            std::int64_t position = index;
            if (position < 0)
            {
                position = static_cast<std::int64_t>(length) + position + 1;
            }
            if (position < 1)
            {
                position = 1;
            }
            if (position > static_cast<std::int64_t>(length) + 1)
            {
                return length;
            }
            return static_cast<std::size_t>(position - 1);
        }

        [[nodiscard]] std::vector<Value> capturesFor(const std::smatch& match, std::size_t absoluteStart, bool includeBounds)
        {
            std::vector<Value> values;
            if (includeBounds)
            {
                values.emplace_back(static_cast<std::int64_t>(absoluteStart + 1U));
                values.emplace_back(static_cast<std::int64_t>(absoluteStart + match.length()));
            }
            if (match.size() > 1U)
            {
                for (std::size_t capture = 1U; capture < match.size(); ++capture)
                {
                    values.emplace_back(match[capture].matched
                        ? match[capture].str() : std::string{});
                }
            }
            else if (!includeBounds)
            {
                values.emplace_back(match.str());
            }
            return values;
        }

        [[nodiscard]] std::string replacementText(std::string_view replacement,
            const std::smatch& match)
        {
            std::string result;
            for (std::size_t index = 0; index < replacement.size(); ++index)
            {
                const char character = replacement[index];
                if (character == '%' && index + 1U < replacement.size())
                {
                    const char code = replacement[++index];
                    if (code == '%')
                    {
                        result.push_back('%');
                    }
                    else if (code == '0')
                    {
                        result += match.str();
                    }
                    else if (code >= '1' && code <= '9')
                    {
                        const std::size_t capture = static_cast<std::size_t>(code - '0');
                        if (capture < match.size() && match[capture].matched)
                        {
                            result += match[capture].str();
                        }
                    }
                    else
                    {
                        throw std::runtime_error("string.gsub: invalid replacement capture");
                    }
                }
                else
                {
                    result.push_back(character);
                }
            }
            return result;
        }

        [[nodiscard]] std::string quoteString(std::string_view text)
        {
            std::string result = "\"";
            for (unsigned char character : text)
            {
                switch (character)
                {
                    case '\\': result += "\\\\"; break;
                    case '"': result += "\\\""; break;
                    case '\n': result += "\\n"; break;
                    case '\r': result += "\\r"; break;
                    case '\t': result += "\\t"; break;
                    case '\0': result += "\\000"; break;
                    default:
                        if (character < 32U || character == 127U)
                        {
                            result += "\\";
                            result += std::to_string(character);
                        }
                        else
                        {
                            result.push_back(static_cast<char>(character));
                        }
                        break;
                }
            }
            result.push_back('"');
            return result;
        }

        [[nodiscard]] std::string formatString(std::span<const Value> args,
            runtime::LuaVersion version, const StandardLibraryOptions& options)
        {
            const std::string& format = detail::requireString(args, 0, "string.format");
            std::string output;
            std::size_t argumentIndex = 1U;
            for (std::size_t index = 0; index < format.size(); ++index)
            {
                if (format[index] != '%')
                {
                    output.push_back(format[index]);
                    continue;
                }
                if (++index >= format.size())
                {
                    throw std::runtime_error("string.format: trailing '%' in format string");
                }
                if (format[index] == '%')
                {
                    output.push_back('%');
                    continue;
                }
                std::string specification = "%";
                while (index < format.size() && std::string_view("-+ #0").find(format[index]) != std::string_view::npos)
                {
                    specification.push_back(format[index++]);
                }
                while (index < format.size() && std::isdigit(static_cast<unsigned char>(format[index])) != 0)
                {
                    specification.push_back(format[index++]);
                }
                int precision = -1;
                if (index < format.size() && format[index] == '.')
                {
                    specification.push_back(format[index++]);
                    precision = 0;
                    while (index < format.size() && std::isdigit(static_cast<unsigned char>(format[index])) != 0)
                    {
                        precision = std::min(precision * 10 + (format[index] - '0'), 1000);
                        specification.push_back(format[index++]);
                    }
                }
                if (index >= format.size() || argumentIndex >= args.size())
                {
                    throw std::runtime_error("string.format: missing format argument");
                }
                const char conversion = format[index];
                specification.push_back(conversion);
                const Value& value = args[argumentIndex++];
                std::ostringstream stream;
                if (conversion == 's')
                {
                    const std::string text = detail::valueString(value, version);
                    if (precision >= 0 && static_cast<std::size_t>(precision) < text.size())
                    {
                        stream << text.substr(0, static_cast<std::size_t>(precision));
                    }
                    else
                    {
                        stream << text;
                    }
                }
                else if (conversion == 'q')
                {
                    const std::string* text = std::get_if<std::string>(&value.storage());
                    if (text == nullptr)
                    {
                        throw std::runtime_error("string.format: %q expects a string");
                    }
                    stream << quoteString(*text);
                }
                else if (std::string_view("diuoxX").find(conversion) != std::string_view::npos)
                {
                    const std::optional<std::int64_t> integer = runtime::NumericSemantics(version).toInteger(value);
                    if (!integer.has_value())
                    {
                        throw std::runtime_error("string.format: integer expected");
                    }
                    if (conversion == 'd' || conversion == 'i') stream << *integer;
                    else if (conversion == 'u') stream << static_cast<std::uint64_t>(*integer);
                    else if (conversion == 'o') stream << std::oct << static_cast<std::uint64_t>(*integer);
                    else if (conversion == 'x') stream << std::hex << std::nouppercase << static_cast<std::uint64_t>(*integer);
                    else stream << std::hex << std::uppercase << static_cast<std::uint64_t>(*integer);
                }
                else if (std::string_view("aAeEfFgG").find(conversion) != std::string_view::npos)
                {
                    const std::optional<double> number = runtime::NumericSemantics(version).toFloat(value);
                    if (!number.has_value())
                    {
                        throw std::runtime_error("string.format: number expected");
                    }
                    if (conversion == 'a' || conversion == 'A') stream << std::hexfloat;
                    else if (conversion == 'e' || conversion == 'E') stream << std::scientific;
                    else if (conversion == 'f' || conversion == 'F') stream << std::fixed;
                    if (precision >= 0) stream << std::setprecision(precision);
                    stream << *number;
                    std::string rendered = stream.str();
                    if (conversion == 'A' || conversion == 'E' || conversion == 'F' || conversion == 'G')
                    {
                        std::transform(rendered.begin(), rendered.end(), rendered.begin(),
                            [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
                    }
                    output += rendered;
                    continue;
                }
                else if (conversion == 'c')
                {
                    const std::optional<std::int64_t> integer = runtime::NumericSemantics(version).toInteger(value);
                    if (!integer.has_value() || *integer < 0 || *integer > 255)
                    {
                        throw std::runtime_error("string.format: character code out of range");
                    }
                    stream << static_cast<char>(*integer);
                }
                else
                {
                    throw std::runtime_error("string.format: unsupported format option");
                }
                output += stream.str();
                detail::checkResultSize(output.size(), options, "string.format");
            }
            return output;
        }
    }

    void installStringLibrary(LibraryContext& context)
    {
        runtime::TablePtr library = context.createTable();

        context.addFunction(library, "len", [](std::span<const Value> args)
        {
            return std::vector<Value>{ Value(static_cast<std::int64_t>(
                detail::requireString(args, 0, "string.len").size())) };
        });

        context.addFunction(library, "sub", [](std::span<const Value> args)
        {
            const std::string& text = detail::requireString(args, 0, "string.sub");
            const std::int64_t firstArg = args.size() > 1U
                ? detail::requireInteger(args, 1, runtime::LuaVersion::Lua55, "string.sub") : 1;
            const std::int64_t lastArg = args.size() > 2U
                ? detail::requireInteger(args, 2, runtime::LuaVersion::Lua55, "string.sub")
                : static_cast<std::int64_t>(text.size());
            const std::size_t first = startOffset(firstArg, text.size());
            std::int64_t last = lastArg;
            if (last < 0) last = static_cast<std::int64_t>(text.size()) + last + 1;
            if (last < 1 || first >= text.size() || static_cast<std::size_t>(last) < first + 1U)
            {
                return std::vector<Value>{ Value(std::string{}) };
            }
            const std::size_t count = std::min(static_cast<std::size_t>(last), text.size()) - first;
            return std::vector<Value>{ Value(text.substr(first, count)) };
        });

        context.addFunction(library, "reverse", [](std::span<const Value> args)
        {
            std::string result = detail::requireString(args, 0, "string.reverse");
            std::reverse(result.begin(), result.end());
            return std::vector<Value>{ Value(std::move(result)) };
        });

        context.addFunction(library, "lower", [](std::span<const Value> args)
        {
            std::string result = detail::requireString(args, 0, "string.lower");
            std::transform(result.begin(), result.end(), result.begin(),
                [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
            return std::vector<Value>{ Value(std::move(result)) };
        });

        context.addFunction(library, "upper", [](std::span<const Value> args)
        {
            std::string result = detail::requireString(args, 0, "string.upper");
            std::transform(result.begin(), result.end(), result.begin(),
                [](unsigned char character) { return static_cast<char>(std::toupper(character)); });
            return std::vector<Value>{ Value(std::move(result)) };
        });

        context.addFunction(library, "rep", [context](std::span<const Value> args)
        {
            const std::string& text = detail::requireString(args, 0, "string.rep");
            const std::int64_t repetitions = detail::requireInteger(args, 1,
                context.version(), "string.rep");
            const std::string separator = args.size() > 2U && !args[2].isNil()
                ? detail::requireString(args, 2, "string.rep") : std::string{};
            if (repetitions <= 0 || text.empty())
            {
                return std::vector<Value>{ Value(std::string{}) };
            }
            const std::uint64_t count = static_cast<std::uint64_t>(repetitions);
            const std::uint64_t total = count * text.size() + (count - 1U) * separator.size();
            if (total > context.options().maximumStringBytes)
            {
                throw std::runtime_error("string.rep: result exceeds configured string limit");
            }
            std::string result;
            result.reserve(static_cast<std::size_t>(total));
            for (std::uint64_t index = 0; index < count; ++index)
            {
                if (index != 0U) result += separator;
                result += text;
            }
            return std::vector<Value>{ Value(std::move(result)) };
        });

        context.addFunction(library, "byte", [](std::span<const Value> args)
        {
            const std::string& text = detail::requireString(args, 0, "string.byte");
            const std::int64_t firstArg = args.size() > 1U
                ? detail::requireInteger(args, 1, runtime::LuaVersion::Lua55, "string.byte") : 1;
            const std::int64_t lastArg = args.size() > 2U
                ? detail::requireInteger(args, 2, runtime::LuaVersion::Lua55, "string.byte") : firstArg;
            const std::int64_t length = static_cast<std::int64_t>(text.size());
            std::int64_t first = firstArg < 0 ? length + firstArg + 1 : firstArg;
            std::int64_t last = lastArg < 0 ? length + lastArg + 1 : lastArg;
            first = std::max<std::int64_t>(first, 1);
            last = std::min<std::int64_t>(last, length);
            if (first > last || first > length) return std::vector<Value>{};
            if (last - first > 100'000) throw std::runtime_error("string.byte: too many results");
            std::vector<Value> values;
            for (std::int64_t index = first; index <= last; ++index)
            {
                values.emplace_back(static_cast<std::int64_t>(
                    static_cast<unsigned char>(text[static_cast<std::size_t>(index - 1)])));
            }
            return values;
        });

        context.addFunction(library, "char", [context](std::span<const Value> args)
        {
            std::string result;
            result.reserve(args.size());
            for (const Value& value : args)
            {
                const std::optional<std::int64_t> byte = runtime::NumericSemantics(context.version()).toInteger(value);
                if (!byte.has_value() || *byte < 0 || *byte > 255)
                {
                    throw std::runtime_error("string.char: value out of range");
                }
                result.push_back(static_cast<char>(*byte));
            }
            detail::checkResultSize(result.size(), context.options(), "string.char");
            return std::vector<Value>{ Value(std::move(result)) };
        });

        context.addFunction(library, "find", [context](std::span<const Value> args)
        {
            const std::string& subject = detail::requireString(args, 0, "string.find");
            const std::string& patternText = detail::requireString(args, 1, "string.find");
            const std::int64_t initial = args.size() > 2U
                ? detail::requireInteger(args, 2, context.version(), "string.find") : 1;
            const bool plain = args.size() > 3U && runtime::isTruthy(args[3]);
            const std::size_t offset = startOffset(initial, subject.size());
            if (plain)
            {
                const std::size_t found = subject.find(patternText, offset);
                if (found == std::string::npos) return std::vector<Value>{ Value::nil() };
                return std::vector<Value>{ Value(static_cast<std::int64_t>(found + 1U)),
                    Value(static_cast<std::int64_t>(found + patternText.size())) };
            }
            const Pattern pattern = compileLuaPattern(patternText);
            const std::string suffix = subject.substr(offset);
            std::smatch match;
            const bool found = pattern.anchored
                ? std::regex_search(suffix, match, pattern.expression, std::regex_constants::match_continuous)
                : std::regex_search(suffix, match, pattern.expression);
            if (!found) return std::vector<Value>{ Value::nil() };
            return capturesFor(match, offset + static_cast<std::size_t>(match.position()), true);
        });

        context.addFunction(library, "match", [context](std::span<const Value> args)
        {
            const std::string& subject = detail::requireString(args, 0, "string.match");
            const std::string& patternText = detail::requireString(args, 1, "string.match");
            const std::int64_t initial = args.size() > 2U
                ? detail::requireInteger(args, 2, context.version(), "string.match") : 1;
            const std::size_t offset = startOffset(initial, subject.size());
            const Pattern pattern = compileLuaPattern(patternText);
            const std::string suffix = subject.substr(offset);
            std::smatch match;
            const bool found = pattern.anchored
                ? std::regex_search(suffix, match, pattern.expression, std::regex_constants::match_continuous)
                : std::regex_search(suffix, match, pattern.expression);
            if (!found) return std::vector<Value>{ Value::nil() };
            if (match.size() > 1U) return capturesFor(match, 0U, false);
            return std::vector<Value>{ Value(match.str()) };
        });

        const runtime::NativeCallback globalMatch = [context](std::span<const Value> args)
        {
            const std::string subject = detail::requireString(args, 0, "string.gmatch");
            const std::string patternText = detail::requireString(args, 1, "string.gmatch");
            struct IteratorState final
            {
                std::string subject;
                Pattern pattern;
                std::size_t position = 0;
            };
            const auto state = std::make_shared<IteratorState>(IteratorState{
                subject, compileLuaPattern(patternText), 0U });
            Value iterator = context.makeFunction("string.gmatch iterator",
                [state](std::span<const Value>)
                {
                    if (state->position > state->subject.size()) return std::vector<Value>{};
                    const std::string suffix = state->subject.substr(state->position);
                    std::smatch match;
                    const bool found = state->pattern.anchored
                        ? std::regex_search(suffix, match, state->pattern.expression,
                            std::regex_constants::match_continuous)
                        : std::regex_search(suffix, match, state->pattern.expression);
                    if (!found)
                    {
                        state->position = state->subject.size() + 1U;
                        return std::vector<Value>{};
                    }
                    const std::size_t offset = state->position + static_cast<std::size_t>(match.position());
                    state->position = offset + static_cast<std::size_t>(match.length());
                    if (match.length() == 0U) ++state->position;
                    return capturesFor(match, offset, false);
                });
            return std::vector<Value>{ std::move(iterator) };
        };
        context.addFunction(library, "gmatch", globalMatch, runtime::LuaVersion::Lua51);
        context.addFunction(library, "gfind", globalMatch,
            runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua50);

        context.addFunction(library, "dump", [context](std::span<const Value> args)
        {
            const runtime::ClosurePtr closure = detail::argument(args, 0, "string.dump").asClosure();
            if (!closure) throw std::runtime_error("string.dump: Lua function expected");
            if (!context.has(HostCapability::BytecodeDump) || !context.options().bytecodeDumper)
            {
                throw std::runtime_error("string.dump: bytecode serialization is not enabled by the host");
            }
            const bool strip = args.size() > 1U && runtime::isTruthy(args[1]);
            const std::optional<std::string> dumped = context.options().bytecodeDumper(closure, strip);
            if (!dumped.has_value()) throw std::runtime_error("string.dump: function cannot be serialized");
            detail::checkResultSize(dumped->size(), context.options(), "string.dump");
            return std::vector<Value>{ Value(*dumped) };
        });

        context.addFunction(library, "gsub", [context](std::span<const Value> args)
        {
            const std::string& subject = detail::requireString(args, 0, "string.gsub");
            const std::string& patternText = detail::requireString(args, 1, "string.gsub");
            if (args.size() < 3U) throw std::runtime_error("string.gsub: replacement expected");
            const Value replacement = args[2];
            const std::int64_t maximum = args.size() > 3U
                ? detail::requireInteger(args, 3, context.version(), "string.gsub")
                : std::numeric_limits<std::int64_t>::max();
            const Pattern pattern = compileLuaPattern(patternText);
            std::string output;
            std::size_t cursor = 0;
            std::size_t substitutions = 0;
            while (cursor <= subject.size() && substitutions < static_cast<std::size_t>(std::max<std::int64_t>(maximum, 0)))
            {
                const std::string suffix = subject.substr(cursor);
                std::smatch match;
                const bool found = pattern.anchored
                    ? std::regex_search(suffix, match, pattern.expression,
                        std::regex_constants::match_continuous)
                    : std::regex_search(suffix, match, pattern.expression);
                if (!found)
                {
                    output += suffix;
                    break;
                }
                const std::size_t local = static_cast<std::size_t>(match.position());
                const std::size_t absolute = cursor + local;
                output.append(subject, cursor, local);
                std::vector<Value> captures;
                if (match.size() > 1U)
                {
                    for (std::size_t capture = 1U; capture < match.size(); ++capture)
                    {
                        captures.emplace_back(match[capture].matched ? match[capture].str() : std::string{});
                    }
                }
                else
                {
                    captures.emplace_back(match.str());
                }

                std::string replacementValue;
                if (const std::string* text = std::get_if<std::string>(&replacement.storage()))
                {
                    replacementValue = replacementText(*text, match);
                }
                else if (replacement.isNumber())
                {
                    replacementValue = detail::valueString(replacement, context.version());
                }
                else if (replacement.isTable())
                {
                    const Value lookup = captures.empty() ? Value(match.str()) : captures.front();
                    const Value result = replacement.asTable()->rawGet(lookup);
                    if (runtime::isTruthy(result)) replacementValue = detail::valueString(result, context.version());
                }
                else if (replacement.isClosure() || replacement.isNativeFunction())
                {
                    const vm::NativeCallResult result = context.interpreter().call(replacement, captures);
                    if (!result.succeeded()) throw std::runtime_error(result.error->message);
                    if (!result.values.empty() && runtime::isTruthy(result.values.front()))
                    {
                        replacementValue = detail::valueString(result.values.front(), context.version());
                    }
                    else
                    {
                        replacementValue = match.str();
                    }
                }
                else
                {
                    throw std::runtime_error("string.gsub: invalid replacement value");
                }
                output += replacementValue;
                ++substitutions;
                cursor = absolute + static_cast<std::size_t>(match.length());
                if (match.length() == 0U)
                {
                    if (cursor < subject.size()) output.push_back(subject[cursor++]);
                    else break;
                }
                detail::checkResultSize(output.size(), context.options(), "string.gsub");
            }
            if (cursor < subject.size()) output.append(subject, cursor, std::string::npos);
            detail::checkResultSize(output.size(), context.options(), "string.gsub");
            return std::vector<Value>{ Value(std::move(output)), Value(static_cast<std::int64_t>(substitutions)) };
        });

        context.addFunction(library, "format", [context](std::span<const Value> args)
        {
            return std::vector<Value>{ Value(formatString(args, context.version(), context.options())) };
        });

        if (runtime::isAtLeast(context.version(), runtime::LuaVersion::Lua53))
        {
            installStringPackFunctions(context, library);
        }

        // The string metatable provides Lua's method syntax: ('text'):sub(...).
        runtime::TablePtr stringMetatable = context.createTable();
        (void)stringMetatable->rawSet(Value("__index"), Value(library));
        (void)context.interpreter().setTypeMetatable(runtime::ValueType::String, stringMetatable);
        context.installModule("string", library);
    }
}
