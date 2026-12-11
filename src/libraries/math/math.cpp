#include <libraries/math/math.hpp>

#include <bit>
#include <cmath>
#include <limits>
#include <memory>
#include <random>

#include <libraries/library_internal.hpp>

namespace lunara::libraries
{
    namespace
    {
        using runtime::Value;

        void addUnary(LibraryContext& context, const runtime::TablePtr& library,
            std::string name, double (*operation)(double))
        {
            context.addFunction(library, std::move(name), [context, operation](std::span<const Value> args)
            {
                const double number = detail::requireNumber(args, 0, context.version(), "math function");
                return std::vector<Value>{ detail::numberValue(operation(number), context.version()) };
            });
        }

        [[nodiscard]] std::int64_t absoluteInteger(std::int64_t value)
        {
            if (value == std::numeric_limits<std::int64_t>::min())
            {
                throw std::runtime_error("math.abs: integer overflow");
            }
            return value < 0 ? -value : value;
        }
    }

    void installMathLibrary(LibraryContext& context)
    {
        const runtime::LuaVersion version = context.version();
        runtime::TablePtr library = context.createTable();
        const auto rng = std::make_shared<std::mt19937_64>(std::random_device{}());

        (void)library->rawSet(Value("pi"), Value(3.141592653589793238462643383279502884));
        (void)library->rawSet(Value("huge"), Value(std::numeric_limits<double>::infinity()));

        context.addFunction(library, "abs", [context](std::span<const Value> args)
        {
            const Value& value = detail::argument(args, 0, "math.abs");
            if (context.version() >= runtime::LuaVersion::Lua53 && value.isInteger())
            {
                return std::vector<Value>{ Value(absoluteInteger(std::get<std::int64_t>(value.storage()))) };
            }
            return std::vector<Value>{ detail::numberValue(
                std::abs(detail::requireNumber(args, 0, context.version(), "math.abs")), context.version()) };
        });

        addUnary(context, library, "acos", std::acos);
        addUnary(context, library, "asin", std::asin);
        addUnary(context, library, "cos", std::cos);
        addUnary(context, library, "exp", std::exp);
        addUnary(context, library, "sin", std::sin);
        addUnary(context, library, "sqrt", std::sqrt);
        addUnary(context, library, "tan", std::tan);
        addUnary(context, library, "deg", [](double x) { return x * 180.0 / 3.14159265358979323846; });
        addUnary(context, library, "rad", [](double x) { return x * 3.14159265358979323846 / 180.0; });

        context.addFunction(library, "atan", [context](std::span<const Value> args)
        {
            const double y = detail::requireNumber(args, 0, context.version(), "math.atan");
            if (runtime::isAtLeast(context.version(), runtime::LuaVersion::Lua53))
            {
                const double x = args.size() > 1U
                    ? detail::requireNumber(args, 1, context.version(), "math.atan") : 1.0;
                return std::vector<Value>{ Value(std::atan2(y, x)) };
            }
            if (args.size() > 1U)
            {
                throw std::runtime_error("math.atan: too many arguments");
            }
            return std::vector<Value>{ Value(std::atan(y)) };
        });

        if (!runtime::isAtLeast(version, runtime::LuaVersion::Lua53))
        {
            context.addFunction(library, "atan2", [](std::span<const Value> args)
            {
                const double y = detail::requireNumber(args, 0, runtime::LuaVersion::Lua52, "math.atan2");
                const double x = detail::requireNumber(args, 1, runtime::LuaVersion::Lua52, "math.atan2");
                return std::vector<Value>{ Value(std::atan2(y, x)) };
            }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua52);
        }

        context.addFunction(library, "ceil", [context](std::span<const Value> args)
        {
            const double result = std::ceil(detail::requireNumber(args, 0, context.version(), "math.ceil"));
            if (runtime::isAtLeast(context.version(), runtime::LuaVersion::Lua53)
                && std::isfinite(result)
                && result >= static_cast<double>(std::numeric_limits<std::int64_t>::min())
                && result < 9223372036854775808.0)
            {
                return std::vector<Value>{ Value(static_cast<std::int64_t>(result)) };
            }
            return std::vector<Value>{ Value(result) };
        });

        context.addFunction(library, "floor", [context](std::span<const Value> args)
        {
            const double result = std::floor(detail::requireNumber(args, 0, context.version(), "math.floor"));
            if (runtime::isAtLeast(context.version(), runtime::LuaVersion::Lua53)
                && std::isfinite(result)
                && result >= static_cast<double>(std::numeric_limits<std::int64_t>::min())
                && result < 9223372036854775808.0)
            {
                return std::vector<Value>{ Value(static_cast<std::int64_t>(result)) };
            }
            return std::vector<Value>{ Value(result) };
        });

        context.addFunction(library, "fmod", [context](std::span<const Value> args)
        {
            const double left = detail::requireNumber(args, 0, context.version(), "math.fmod");
            const double right = detail::requireNumber(args, 1, context.version(), "math.fmod");
            if (right == 0.0) throw std::runtime_error("math.fmod: zero divisor");
            return std::vector<Value>{ detail::numberValue(std::fmod(left, right), context.version()) };
        }, runtime::LuaVersion::Lua51);

        context.addFunction(library, "modf", [context](std::span<const Value> args)
        {
            double integral = 0.0;
            const double fraction = std::modf(
                detail::requireNumber(args, 0, context.version(), "math.modf"), &integral);
            Value integralValue(integral);
            if (runtime::isAtLeast(context.version(), runtime::LuaVersion::Lua53)
                && std::isfinite(integral)
                && integral >= static_cast<double>(std::numeric_limits<std::int64_t>::min())
                && integral < 9223372036854775808.0)
            {
                integralValue = Value(static_cast<std::int64_t>(integral));
            }
            return std::vector<Value>{ integralValue, Value(fraction) };
        });

        context.addFunction(library, "log", [context](std::span<const Value> args)
        {
            const double number = detail::requireNumber(args, 0, context.version(), "math.log");
            if (args.size() > 1U && !runtime::isAtLeast(context.version(), runtime::LuaVersion::Lua52))
            {
                throw std::runtime_error("math.log: too many arguments");
            }
            const double result = args.size() > 1U
                ? std::log(number) / std::log(detail::requireNumber(args, 1, context.version(), "math.log"))
                : std::log(number);
            return std::vector<Value>{ Value(result) };
        });

        context.addFunction(library, "max", [context](std::span<const Value> args)
        {
            if (args.empty()) throw std::runtime_error("math.max: at least one value expected");
            Value best = args.front();
            for (std::size_t index = 1U; index < args.size(); ++index)
            {
                const Value& candidate = args[index];
                const std::optional<int> comparison = runtime::NumericSemantics(context.version()).compare(candidate, best);
                if (!comparison.has_value()) throw std::runtime_error("math.max: number expected");
                if (*comparison > 0) best = candidate;
            }
            return std::vector<Value>{ runtime::NumericSemantics(context.version()).normalize(best) };
        });

        context.addFunction(library, "min", [context](std::span<const Value> args)
        {
            if (args.empty()) throw std::runtime_error("math.min: at least one value expected");
            Value best = args.front();
            for (std::size_t index = 1U; index < args.size(); ++index)
            {
                const Value& candidate = args[index];
                const std::optional<int> comparison = runtime::NumericSemantics(context.version()).compare(candidate, best);
                if (!comparison.has_value()) throw std::runtime_error("math.min: number expected");
                if (*comparison < 0) best = candidate;
            }
            return std::vector<Value>{ runtime::NumericSemantics(context.version()).normalize(best) };
        });

        context.addFunction(library, "random", [rng, context](std::span<const Value> args)
        {
            if (args.empty())
            {
                const std::uint64_t raw = (*rng)();
                const double value = static_cast<double>(raw >> 11U) * (1.0 / 9007199254740992.0);
                return std::vector<Value>{ Value(value) };
            }
            const std::int64_t minimum = args.size() > 1U
                ? detail::requireInteger(args, 0, context.version(), "math.random")
                : 1;
            const std::int64_t maximum = args.size() > 1U
                ? detail::requireInteger(args, 1, context.version(), "math.random")
                : detail::requireInteger(args, 0, context.version(), "math.random");
            if (minimum > maximum) throw std::runtime_error("math.random: interval is empty");
            if (minimum == 0 && maximum == 0 && runtime::isAtLeast(context.version(), runtime::LuaVersion::Lua54))
            {
                return std::vector<Value>{ Value(std::bit_cast<std::int64_t>((*rng)())) };
            }
            std::uniform_int_distribution<std::int64_t> distribution(minimum, maximum);
            return std::vector<Value>{ runtime::NumericSemantics(context.version()).normalize(
                Value(distribution(*rng))) };
        });

        context.addFunction(library, "randomseed", [rng, context](std::span<const Value> args)
        {
            const std::int64_t first = args.empty() ? 0
                : detail::requireInteger(args, 0, context.version(), "math.randomseed");
            const std::int64_t second = args.size() > 1U
                ? detail::requireInteger(args, 1, context.version(), "math.randomseed") : 0;
            rng->seed(static_cast<std::uint64_t>(first)
                ^ (static_cast<std::uint64_t>(second) + 0x9E3779B97F4A7C15ULL));
            if (runtime::isAtLeast(context.version(), runtime::LuaVersion::Lua54))
            {
                return std::vector<Value>{ Value(first), Value(second) };
            }
            return std::vector<Value>{};
        });

        if (version == runtime::LuaVersion::Lua50)
        {
            context.addFunction(library, "mod", [context](std::span<const Value> args)
            {
                const double left = detail::requireNumber(args, 0, context.version(), "math.mod");
                const double right = detail::requireNumber(args, 1, context.version(), "math.mod");
                return std::vector<Value>{ Value(left - std::floor(left / right) * right) };
            }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua50);
        }

        if (!runtime::isAtLeast(version, runtime::LuaVersion::Lua53))
        {
            addUnary(context, library, "cosh", std::cosh);
            addUnary(context, library, "sinh", std::sinh);
            addUnary(context, library, "tanh", std::tanh);
            addUnary(context, library, "log10", std::log10);
            context.addFunction(library, "pow", [context](std::span<const Value> args)
            {
                const double left = detail::requireNumber(args, 0, context.version(), "math.pow");
                const double right = detail::requireNumber(args, 1, context.version(), "math.pow");
                return std::vector<Value>{ Value(std::pow(left, right)) };
            }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua52);
            context.addFunction(library, "frexp", [](std::span<const Value> args)
            {
                int exponent = 0;
                const double mantissa = std::frexp(detail::requireNumber(args, 0,
                    runtime::LuaVersion::Lua52, "math.frexp"), &exponent);
                return std::vector<Value>{ Value(mantissa), Value(static_cast<std::int64_t>(exponent)) };
            }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua52);
            context.addFunction(library, "ldexp", [](std::span<const Value> args)
            {
                const double mantissa = detail::requireNumber(args, 0,
                    runtime::LuaVersion::Lua52, "math.ldexp");
                const std::int64_t exponent = detail::requireInteger(args, 1,
                    runtime::LuaVersion::Lua52, "math.ldexp");
                if (exponent < std::numeric_limits<int>::min()
                    || exponent > std::numeric_limits<int>::max())
                {
                    throw std::runtime_error("math.ldexp: exponent out of range");
                }
                return std::vector<Value>{ Value(std::ldexp(mantissa, static_cast<int>(exponent))) };
            }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua52);
        }

        if (runtime::isAtLeast(version, runtime::LuaVersion::Lua53))
        {
            (void)library->rawSet(Value("maxinteger"), Value(std::numeric_limits<std::int64_t>::max()));
            (void)library->rawSet(Value("mininteger"), Value(std::numeric_limits<std::int64_t>::min()));
            context.addFunction(library, "tointeger", [context](std::span<const Value> args)
            {
                const std::optional<std::int64_t> integer = runtime::NumericSemantics(context.version())
                    .toInteger(detail::argument(args, 0, "math.tointeger"));
                return std::vector<Value>{ integer.has_value() ? Value(*integer) : Value::nil() };
            }, runtime::LuaVersion::Lua53);
            context.addFunction(library, "type", [](std::span<const Value> args)
            {
                const Value& value = detail::argument(args, 0, "math.type");
                if (value.isInteger()) return std::vector<Value>{ Value("integer") };
                if (value.isFloat()) return std::vector<Value>{ Value("float") };
                return std::vector<Value>{ Value::nil() };
            }, runtime::LuaVersion::Lua53);
            context.addFunction(library, "ult", [context](std::span<const Value> args)
            {
                const std::int64_t left = detail::requireInteger(args, 0, context.version(), "math.ult");
                const std::int64_t right = detail::requireInteger(args, 1, context.version(), "math.ult");
                return std::vector<Value>{ Value(static_cast<std::uint64_t>(left)
                    < static_cast<std::uint64_t>(right)) };
            }, runtime::LuaVersion::Lua53);
        }

        context.installModule("math", library);
    }
}
