#pragma once

#include <cstddef>
#include <string_view>

namespace lunara::compiler
{
    enum class TokenKind
    {
        EndOfFile,
        Invalid,
        Identifier,
        Keyword,
        Number,
        String,

        Plus,
        Minus,
        Multiply,
        Divide,
        FloorDivide,
        Modulo,
        Power,
        Length,
        BitwiseAnd,
        BitwiseNot,
        BitwiseOr,
        ShiftLeft,
        ShiftRight,

        Assign,
        Equal,
        NotEqual,
        Less,
        LessEqual,
        Greater,
        GreaterEqual,

        LeftParen,
        RightParen,
        LeftBrace,
        RightBrace,
        LeftBracket,
        RightBracket,
        Semicolon,
        Colon,
        DoubleColon,
        Comma,
        Dot,
        Concatenate,
        Vararg
    };

    enum class LexError
    {
        None,
        UnexpectedCharacter,
        UnsupportedFeature,
        MalformedNumber,
        UnterminatedString,
        UnterminatedLongString,
        InvalidEscapeSequence
    };

    struct SourceLocation
    {
        std::size_t offset = 0;
        std::size_t line = 1;
        std::size_t column = 1;
    };

   
    struct Token
    {
        TokenKind kind = TokenKind::Invalid;

        // lexeme is a view into the source passed to Lexer; keep that source alive
        // for at least as long as any tokens that use it.
        std::string_view lexeme;
        SourceLocation location;
        LexError error = LexError::None;
    };
}
