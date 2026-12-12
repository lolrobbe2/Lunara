
#include <libraries/library_internal.hpp>
#include <libraries/math/math.hpp>

#include <bit>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>

namespace lunara::libraries::internal {
namespace detail = ::lunara::libraries::detail;

using runtime::LuaVersion;
using runtime::Value;

// -------------------------------------------------------------------------
// Helpers
// -------------------------------------------------------------------------

void MathLibrary::addUnary(LibraryContext& context, const runtime::TablePtr& library,
                           std::string name, UnaryOperation operation)
{
    context.addFunction(library, std::move(name),
                        std::bind_front(&MathLibrary::unary, context, operation));
}

std::int64_t MathLibrary::absoluteInteger(std::int64_t value)
{
    if (value == std::numeric_limits<std::int64_t>::min()) {
        throw std::runtime_error("math.abs: integer overflow");
    }

    return value < 0 ? -value : value;
}

double MathLibrary::degrees(double value)
{
    return value * 180.0 / 3.14159265358979323846;
}

double MathLibrary::radians(double value)
{
    return value * 3.14159265358979323846 / 180.0;
}

// -------------------------------------------------------------------------
// Unary operations
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::unary(const LibraryContext& context, UnaryOperation operation,
                                      std::span<const Value> args)
{
    const double number = detail::requireNumber(args, 0, context.version(), "math function");

    return {detail::numberValue(operation(number), context.version())};
}

// -------------------------------------------------------------------------
// abs
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::abs(const LibraryContext& context, std::span<const Value> args)
{
    const Value& value = detail::argument(args, 0, "math.abs");

    if (context.version() >= LuaVersion::Lua53 && value.isInteger()) {
        return {Value(absoluteInteger(std::get<std::int64_t>(value.storage())))};
    }

    return {
        detail::numberValue(std::abs(detail::requireNumber(args, 0, context.version(), "math.abs")),
                            context.version())};
}

// -------------------------------------------------------------------------
// atan
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::atan(const LibraryContext& context, std::span<const Value> args)
{
    const double y = detail::requireNumber(args, 0, context.version(), "math.atan");

    if (runtime::isAtLeast(context.version(), LuaVersion::Lua53)) {
        const double x =
            args.size() > 1U ? detail::requireNumber(args, 1, context.version(), "math.atan") : 1.0;

        return {Value(std::atan2(y, x))};
    }

    if (args.size() > 1U) {
        throw std::runtime_error("math.atan: too many arguments");
    }

    return {Value(std::atan(y))};
}

// -------------------------------------------------------------------------
// atan2
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::atan2(std::span<const Value> args)
{
    const double y = detail::requireNumber(args, 0, LuaVersion::Lua52, "math.atan2");

    const double x = detail::requireNumber(args, 1, LuaVersion::Lua52, "math.atan2");

    return {Value(std::atan2(y, x))};
}

// -------------------------------------------------------------------------
// ceil
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::ceil(const LibraryContext& context, std::span<const Value> args)
{
    const double result = std::ceil(detail::requireNumber(args, 0, context.version(), "math.ceil"));

    if (runtime::isAtLeast(context.version(), LuaVersion::Lua53) && std::isfinite(result) &&
        result >= static_cast<double>(std::numeric_limits<std::int64_t>::min()) &&
        result < 9223372036854775808.0) {
        return {Value(static_cast<std::int64_t>(result))};
    }

    return {Value(result)};
}

// -------------------------------------------------------------------------
// floor
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::floor(const LibraryContext& context, std::span<const Value> args)
{
    const double result =
        std::floor(detail::requireNumber(args, 0, context.version(), "math.floor"));

    if (runtime::isAtLeast(context.version(), LuaVersion::Lua53) && std::isfinite(result) &&
        result >= static_cast<double>(std::numeric_limits<std::int64_t>::min()) &&
        result < 9223372036854775808.0) {
        return {Value(static_cast<std::int64_t>(result))};
    }

    return {Value(result)};
}

// -------------------------------------------------------------------------
// fmod
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::fmod(const LibraryContext& context, std::span<const Value> args)
{
    const double left = detail::requireNumber(args, 0, context.version(), "math.fmod");

    const double right = detail::requireNumber(args, 1, context.version(), "math.fmod");

    if (right == 0.0) {
        throw std::runtime_error("math.fmod: zero divisor");
    }

    return {detail::numberValue(std::fmod(left, right), context.version())};
}

// -------------------------------------------------------------------------
// modf
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::modf(const LibraryContext& context, std::span<const Value> args)
{
    double integral = 0.0;

    const double fraction =
        std::modf(detail::requireNumber(args, 0, context.version(), "math.modf"), &integral);

    Value integralValue(integral);

    if (runtime::isAtLeast(context.version(), LuaVersion::Lua53) && std::isfinite(integral) &&
        integral >= static_cast<double>(std::numeric_limits<std::int64_t>::min()) &&
        integral < 9223372036854775808.0) {
        integralValue = Value(static_cast<std::int64_t>(integral));
    }

    return {integralValue, Value(fraction)};
}

// -------------------------------------------------------------------------
// log
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::log(const LibraryContext& context, std::span<const Value> args)
{
    const double number = detail::requireNumber(args, 0, context.version(), "math.log");

    if (args.size() > 1U && !runtime::isAtLeast(context.version(), LuaVersion::Lua52)) {
        throw std::runtime_error("math.log: too many arguments");
    }

    const double result =
        args.size() > 1U
            ? std::log(number) /
                  std::log(detail::requireNumber(args, 1, context.version(), "math.log"))
            : std::log(number);

    return {Value(result)};
}

// -------------------------------------------------------------------------
// max
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::max(const LibraryContext& context, std::span<const Value> args)
{
    if (args.empty()) {
        throw std::runtime_error("math.max: at least one value expected");
    }

    Value best = args.front();

    for (std::size_t index = 1U; index < args.size(); ++index) {
        const Value& candidate = args[index];

        const std::optional<int> comparison =
            runtime::NumericSemantics(context.version()).compare(candidate, best);

        if (!comparison.has_value()) {
            throw std::runtime_error("math.max: number expected");
        }

        if (*comparison > 0) {
            best = candidate;
        }
    }

    return {runtime::NumericSemantics(context.version()).normalize(best)};
}

// -------------------------------------------------------------------------
// min
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::min(const LibraryContext& context, std::span<const Value> args)
{
    if (args.empty()) {
        throw std::runtime_error("math.min: at least one value expected");
    }

    Value best = args.front();

    for (std::size_t index = 1U; index < args.size(); ++index) {
        const Value& candidate = args[index];

        const std::optional<int> comparison =
            runtime::NumericSemantics(context.version()).compare(candidate, best);

        if (!comparison.has_value()) {
            throw std::runtime_error("math.min: number expected");
        }

        if (*comparison < 0) {
            best = candidate;
        }
    }

    return {runtime::NumericSemantics(context.version()).normalize(best)};
}

// -------------------------------------------------------------------------
// random
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::random(const std::shared_ptr<std::mt19937_64>& rng,
                                       const LibraryContext& context, std::span<const Value> args)
{
    if (args.empty()) {
        const std::uint64_t raw = (*rng)();

        const double value = static_cast<double>(raw >> 11U) * (1.0 / 9007199254740992.0);

        return {Value(value)};
    }

    const std::int64_t minimum =
        args.size() > 1U ? detail::requireInteger(args, 0, context.version(), "math.random") : 1;

    const std::int64_t maximum =
        args.size() > 1U ? detail::requireInteger(args, 1, context.version(), "math.random")
                         : detail::requireInteger(args, 0, context.version(), "math.random");

    if (minimum > maximum) {
        throw std::runtime_error("math.random: interval is empty");
    }

    if (minimum == 0 && maximum == 0 && runtime::isAtLeast(context.version(), LuaVersion::Lua54)) {
        return {Value(std::bit_cast<std::int64_t>((*rng)()))};
    }

    std::uniform_int_distribution<std::int64_t> distribution(minimum, maximum);

    return {runtime::NumericSemantics(context.version()).normalize(Value(distribution(*rng)))};
}

// -------------------------------------------------------------------------
// randomseed
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::randomseed(const std::shared_ptr<std::mt19937_64>& rng,
                                           const LibraryContext&                   context,
                                           std::span<const Value>                  args)
{
    const std::int64_t first =
        args.empty() ? 0 : detail::requireInteger(args, 0, context.version(), "math.randomseed");

    const std::int64_t second =
        args.size() > 1U ? detail::requireInteger(args, 1, context.version(), "math.randomseed")
                         : 0;

    rng->seed(static_cast<std::uint64_t>(first) ^
              (static_cast<std::uint64_t>(second) + 0x9E3779B97F4A7C15ULL));

    if (runtime::isAtLeast(context.version(), LuaVersion::Lua54)) {
        return {Value(first), Value(second)};
    }

    return {};
}

// -------------------------------------------------------------------------
// mod (Lua 5.0)
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::mod(const LibraryContext& context, std::span<const Value> args)
{
    const double left = detail::requireNumber(args, 0, context.version(), "math.mod");

    const double right = detail::requireNumber(args, 1, context.version(), "math.mod");

    return {Value(left - std::floor(left / right) * right)};
}

// -------------------------------------------------------------------------
// pow
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::pow(const LibraryContext& context, std::span<const Value> args)
{
    const double left = detail::requireNumber(args, 0, context.version(), "math.pow");

    const double right = detail::requireNumber(args, 1, context.version(), "math.pow");

    return {Value(std::pow(left, right))};
}

// -------------------------------------------------------------------------
// frexp
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::frexp(std::span<const Value> args)
{
    int exponent = 0;

    const double mantissa =
        std::frexp(detail::requireNumber(args, 0, LuaVersion::Lua52, "math.frexp"), &exponent);

    return {Value(mantissa), Value(static_cast<std::int64_t>(exponent))};
}

// -------------------------------------------------------------------------
// ldexp
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::ldexp(std::span<const Value> args)
{
    const double mantissa = detail::requireNumber(args, 0, LuaVersion::Lua52, "math.ldexp");

    const std::int64_t exponent = detail::requireInteger(args, 1, LuaVersion::Lua52, "math.ldexp");

    if (exponent < std::numeric_limits<int>::min() || exponent > std::numeric_limits<int>::max()) {
        throw std::runtime_error("math.ldexp: exponent out of range");
    }

    return {Value(std::ldexp(mantissa, static_cast<int>(exponent)))};
}

// -------------------------------------------------------------------------
// tointeger
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::toInteger(const LibraryContext&  context,
                                          std::span<const Value> args)
{
    const std::optional<std::int64_t> integer =
        runtime::NumericSemantics(context.version())
            .toInteger(detail::argument(args, 0, "math.tointeger"));

    return {integer.has_value() ? Value(*integer) : Value::nil()};
}

// -------------------------------------------------------------------------
// type
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::type(std::span<const Value> args)
{
    const Value& value = detail::argument(args, 0, "math.type");

    if (value.isInteger()) {
        return {Value("integer")};
    }

    if (value.isFloat()) {
        return {Value("float")};
    }

    return {Value::nil()};
}

// -------------------------------------------------------------------------
// ult
// -------------------------------------------------------------------------

std::vector<Value> MathLibrary::ult(const LibraryContext& context, std::span<const Value> args)
{
    const std::int64_t left = detail::requireInteger(args, 0, context.version(), "math.ult");

    const std::int64_t right = detail::requireInteger(args, 1, context.version(), "math.ult");

    return {Value(static_cast<std::uint64_t>(left) < static_cast<std::uint64_t>(right))};
}

// -------------------------------------------------------------------------
// Installation
// -------------------------------------------------------------------------

void MathLibrary::install(LibraryContext& context)
{
    const LuaVersion version = context.version();

    runtime::TablePtr library = context.createTable();

    const auto rng = std::make_shared<std::mt19937_64>(std::random_device{}());

    (void)library->rawSet(Value("pi"), Value(3.141592653589793238462643383279502884));

    (void)library->rawSet(Value("huge"), Value(std::numeric_limits<double>::infinity()));

    context.addFunction(library, "abs", std::bind_front(&MathLibrary::abs, context));

    addUnary(context, library, "acos", std::acos);
    addUnary(context, library, "asin", std::asin);
    addUnary(context, library, "cos", std::cos);
    addUnary(context, library, "exp", std::exp);
    addUnary(context, library, "sin", std::sin);
    addUnary(context, library, "sqrt", std::sqrt);
    addUnary(context, library, "tan", std::tan);
    addUnary(context, library, "deg", &MathLibrary::degrees);
    addUnary(context, library, "rad", &MathLibrary::radians);

    context.addFunction(library, "atan", std::bind_front(&MathLibrary::atan, context));

    if (!runtime::isAtLeast(version, LuaVersion::Lua53)) {
        context.addFunction(library, "atan2", &MathLibrary::atan2, LuaVersion::Lua50,
                            LuaVersion::Lua52);
    }

    context.addFunction(library, "ceil", std::bind_front(&MathLibrary::ceil, context));

    context.addFunction(library, "floor", std::bind_front(&MathLibrary::floor, context));

    context.addFunction(library, "fmod", std::bind_front(&MathLibrary::fmod, context),
                        LuaVersion::Lua51);

    context.addFunction(library, "modf", std::bind_front(&MathLibrary::modf, context));

    context.addFunction(library, "log", std::bind_front(&MathLibrary::log, context));

    context.addFunction(library, "max", std::bind_front(&MathLibrary::max, context));

    context.addFunction(library, "min", std::bind_front(&MathLibrary::min, context));

    context.addFunction(library, "random", std::bind_front(&MathLibrary::random, rng, context));

    context.addFunction(library, "randomseed",
                        std::bind_front(&MathLibrary::randomseed, rng, context));

    if (version == LuaVersion::Lua50) {
        context.addFunction(library, "mod", std::bind_front(&MathLibrary::mod, context),
                            LuaVersion::Lua50, LuaVersion::Lua50);
    }

    if (!runtime::isAtLeast(version, LuaVersion::Lua53)) {
        addUnary(context, library, "cosh", std::cosh);
        addUnary(context, library, "sinh", std::sinh);
        addUnary(context, library, "tanh", std::tanh);
        addUnary(context, library, "log10", std::log10);

        context.addFunction(library, "pow", std::bind_front(&MathLibrary::pow, context),
                            LuaVersion::Lua50, LuaVersion::Lua52);

        context.addFunction(library, "frexp", &MathLibrary::frexp, LuaVersion::Lua50,
                            LuaVersion::Lua52);

        context.addFunction(library, "ldexp", &MathLibrary::ldexp, LuaVersion::Lua50,
                            LuaVersion::Lua52);
    }

    if (runtime::isAtLeast(version, LuaVersion::Lua53)) {
        (void)library->rawSet(Value("maxinteger"), Value(std::numeric_limits<std::int64_t>::max()));

        (void)library->rawSet(Value("mininteger"), Value(std::numeric_limits<std::int64_t>::min()));

        context.addFunction(library, "tointeger", std::bind_front(&MathLibrary::toInteger, context),
                            LuaVersion::Lua53);

        context.addFunction(library, "type", &MathLibrary::type, LuaVersion::Lua53);

        context.addFunction(library, "ult", std::bind_front(&MathLibrary::ult, context),
                            LuaVersion::Lua53);
    }

    context.installModule("math", library);
}

} // namespace lunara::libraries::internal

namespace lunara::libraries {
void installMathLibrary(LibraryContext& context)
{
    internal::MathLibrary::install(context);
}
} // namespace lunara::libraries
