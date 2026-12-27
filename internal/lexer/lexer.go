package lexer

import (
	"fmt"
	"strings"
)

// Kind identifies the category of a lexical token.
type Kind int

const (
	EOF Kind = iota
	Illegal

	// Literals and identifiers
	Ident
	Int
	String

	// Keywords
	Module
	Import
	Fn
	Struct
	Class
	Enum
	Let
	Var
	If
	Else
	While
	For
	In
	Match
	Return
	True
	False
	Null
	New
	As
	Volatile
	Defer

	// Punctuation and operators
	LParen    // (
	RParen    // )
	LBrace    // {
	RBrace    // }
	LBracket  // [
	RBracket  // ]
	Comma     // ,
	Colon     // :
	Semicolon // ;
	Dot       // .
	DotDot    // ..
	At        // @
	Eq        // =
	EqEq      // ==
	FatArrow  // =>
	Bang      // !
	BangEq    // !=
	Lt        // <
	LtEq      // <=
	Gt        // >
	GtEq      // >=
	Plus      // +
	PlusEq    // +=
	Minus     // -
	MinusEq   // -=
	Star      // *
	Slash     // /
	Percent   // %
	Amp       // &
	AmpAmp    // &&
	Pipe      // |
	PipePipe  // ||
	Caret     // ^
	LtLt      // <<
	GtGt      // >>
)

var keywords = map[string]Kind{
	"module":   Module,
	"import":   Import,
	"fn":       Fn,
	"struct":   Struct,
	"class":    Class,
	"enum":     Enum,
	"let":      Let,
	"var":      Var,
	"if":       If,
	"else":     Else,
	"while":    While,
	"for":      For,
	"in":       In,
	"match":    Match,
	"return":   Return,
	"true":     True,
	"false":    False,
	"null":     Null,
	"new":      New,
	"as":       As,
	"volatile": Volatile,
	"defer":    Defer,
}

var kindNames = map[Kind]string{
	EOF:       "EOF",
	Illegal:   "ILLEGAL",
	Ident:     "IDENT",
	Int:       "INT",
	String:    "STRING",
	Module:    "module",
	Import:    "import",
	Fn:        "fn",
	Struct:    "struct",
	Class:     "class",
	Enum:      "enum",
	Let:       "let",
	Var:       "var",
	If:        "if",
	Else:      "else",
	While:     "while",
	For:       "for",
	In:        "in",
	Match:     "match",
	Return:    "return",
	True:      "true",
	False:     "false",
	Null:      "null",
	New:       "new",
	As:        "as",
	Volatile:  "volatile",
	Defer:     "defer",
	LParen:    "(",
	RParen:    ")",
	LBrace:    "{",
	RBrace:    "}",
	LBracket:  "[",
	RBracket:  "]",
	Comma:     ",",
	Colon:     ":",
	Semicolon: ";",
	Dot:       ".",
	DotDot:    "..",
	At:        "@",
	Eq:        "=",
	EqEq:      "==",
	FatArrow:  "=>",
	Bang:      "!",
	BangEq:    "!=",
	Lt:        "<",
	LtEq:      "<=",
	Gt:        ">",
	GtEq:      ">=",
	Plus:      "+",
	PlusEq:    "+=",
	Minus:     "-",
	MinusEq:   "-=",
	Star:      "*",
	Slash:     "/",
	Percent:   "%",
	Amp:       "&",
	AmpAmp:    "&&",
	Pipe:      "|",
	PipePipe:  "||",
	Caret:     "^",
	LtLt:      "<<",
	GtGt:      ">>",
}

func (k Kind) String() string {
	if s, ok := kindNames[k]; ok {
		return s
	}
	return fmt.Sprintf("Token(%d)", int(k))
}

// Pos represents a 1-based source location.
type Pos struct {
	Line int
	Col  int
}

func (p Pos) String() string {
	return fmt.Sprintf("%d:%d", p.Line, p.Col)
}

// Token is a single lexed unit from an Orbis source file.
type Token struct {
	Kind Kind
	Text string
	Pos  Pos
}

// Lexer scans Orbis source code into tokens.
type Lexer struct {
	src  string
	pos  int
	line int
	col  int
}

// NewLexer creates a Lexer for the given source string.
func NewLexer(src string) *Lexer {
	return &Lexer{src: src, line: 1, col: 1}
}

// Tokenize returns all tokens including the terminating EOF token.
func Tokenize(src string) ([]Token, error) {
	l := NewLexer(src)
	var toks []Token
	for {
		tok, err := l.Next()
		if err != nil {
			return nil, err
		}
		toks = append(toks, tok)
		if tok.Kind == EOF {
			return toks, nil
		}
	}
}

func (l *Lexer) peek() byte {
	if l.pos >= len(l.src) {
		return 0
	}
	return l.src[l.pos]
}

func (l *Lexer) peekAt(offset int) byte {
	idx := l.pos + offset
	if idx >= len(l.src) {
		return 0
	}
	return l.src[idx]
}

func (l *Lexer) advance() byte {
	ch := l.src[l.pos]
	l.pos++
	if ch == '\n' {
		l.line++
		l.col = 1
	} else {
		l.col++
	}
	return ch
}

func (l *Lexer) skipWhitespaceAndComments() {
	for l.pos < len(l.src) {
		ch := l.peek()
		if ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' {
			l.advance()
			continue
		}
		if ch == '/' && l.peekAt(1) == '/' {
			for l.pos < len(l.src) && l.peek() != '\n' {
				l.advance()
			}
			continue
		}
		if ch == '/' && l.peekAt(1) == '*' {
			l.advance()
			l.advance()
			for l.pos < len(l.src) {
				if l.peek() == '*' && l.peekAt(1) == '/' {
					l.advance()
					l.advance()
					break
				}
				l.advance()
			}
			continue
		}
		break
	}
}

// Next returns the next token from the source.
func (l *Lexer) Next() (Token, error) {
	l.skipWhitespaceAndComments()
	p := Pos{Line: l.line, Col: l.col}
	if l.pos >= len(l.src) {
		return Token{Kind: EOF, Pos: p}, nil
	}

	ch := l.peek()

	// Identifiers and keywords
	if isIdentStart(ch) {
		start := l.pos
		for l.pos < len(l.src) && isIdentPart(l.peek()) {
			l.advance()
		}
		text := l.src[start:l.pos]
		if kw, ok := keywords[text]; ok {
			return Token{Kind: kw, Text: text, Pos: p}, nil
		}
		return Token{Kind: Ident, Text: text, Pos: p}, nil
	}

	// Integer literals (decimal and hex)
	if isDigit(ch) {
		start := l.pos
		if ch == '0' && (l.peekAt(1) == 'x' || l.peekAt(1) == 'X') {
			l.advance()
			l.advance()
			hexStart := l.pos
			for l.pos < len(l.src) && (isHexDigit(l.peek()) || l.peek() == '_') {
				l.advance()
			}
			if l.pos == hexStart {
				return Token{}, fmt.Errorf("%s: invalid hex literal", p)
			}
		} else {
			for l.pos < len(l.src) && (isDigit(l.peek()) || l.peek() == '_') {
				l.advance()
			}
		}
		return Token{Kind: Int, Text: l.src[start:l.pos], Pos: p}, nil
	}

	// String literals
	if ch == '"' {
		return l.readString(p)
	}

	// Two-character operators
	l.advance()
	switch ch {
	case '(':
		return Token{Kind: LParen, Text: "(", Pos: p}, nil
	case ')':
		return Token{Kind: RParen, Text: ")", Pos: p}, nil
	case '{':
		return Token{Kind: LBrace, Text: "{", Pos: p}, nil
	case '}':
		return Token{Kind: RBrace, Text: "}", Pos: p}, nil
	case '[':
		return Token{Kind: LBracket, Text: "[", Pos: p}, nil
	case ']':
		return Token{Kind: RBracket, Text: "]", Pos: p}, nil
	case ',':
		return Token{Kind: Comma, Text: ",", Pos: p}, nil
	case ':':
		return Token{Kind: Colon, Text: ":", Pos: p}, nil
	case ';':
		return Token{Kind: Semicolon, Text: ";", Pos: p}, nil
	case '.':
		if l.peek() == '.' {
			l.advance()
			return Token{Kind: DotDot, Text: "..", Pos: p}, nil
		}
		return Token{Kind: Dot, Text: ".", Pos: p}, nil
	case '@':
		return Token{Kind: At, Text: "@", Pos: p}, nil
	case '+':
		if l.peek() == '=' {
			l.advance()
			return Token{Kind: PlusEq, Text: "+=", Pos: p}, nil
		}
		return Token{Kind: Plus, Text: "+", Pos: p}, nil
	case '-':
		if l.peek() == '=' {
			l.advance()
			return Token{Kind: MinusEq, Text: "-=", Pos: p}, nil
		}
		return Token{Kind: Minus, Text: "-", Pos: p}, nil
	case '*':
		return Token{Kind: Star, Text: "*", Pos: p}, nil
	case '/':
		return Token{Kind: Slash, Text: "/", Pos: p}, nil
	case '%':
		return Token{Kind: Percent, Text: "%", Pos: p}, nil
	case '=':
		if l.peek() == '=' {
			l.advance()
			return Token{Kind: EqEq, Text: "==", Pos: p}, nil
		}
		if l.peek() == '>' {
			l.advance()
			return Token{Kind: FatArrow, Text: "=>", Pos: p}, nil
		}
		return Token{Kind: Eq, Text: "=", Pos: p}, nil
	case '!':
		if l.peek() == '=' {
			l.advance()
			return Token{Kind: BangEq, Text: "!=", Pos: p}, nil
		}
		return Token{Kind: Bang, Text: "!", Pos: p}, nil
	case '<':
		if l.peek() == '=' {
			l.advance()
			return Token{Kind: LtEq, Text: "<=", Pos: p}, nil
		}
		if l.peek() == '<' {
			l.advance()
			return Token{Kind: LtLt, Text: "<<", Pos: p}, nil
		}
		return Token{Kind: Lt, Text: "<", Pos: p}, nil
	case '>':
		if l.peek() == '=' {
			l.advance()
			return Token{Kind: GtEq, Text: ">=", Pos: p}, nil
		}
		if l.peek() == '>' {
			l.advance()
			return Token{Kind: GtGt, Text: ">>", Pos: p}, nil
		}
		return Token{Kind: Gt, Text: ">", Pos: p}, nil
	case '&':
		if l.peek() == '&' {
			l.advance()
			return Token{Kind: AmpAmp, Text: "&&", Pos: p}, nil
		}
		return Token{Kind: Amp, Text: "&", Pos: p}, nil
	case '|':
		if l.peek() == '|' {
			l.advance()
			return Token{Kind: PipePipe, Text: "||", Pos: p}, nil
		}
		return Token{Kind: Pipe, Text: "|", Pos: p}, nil
	case '^':
		return Token{Kind: Caret, Text: "^", Pos: p}, nil
	default:
		return Token{}, fmt.Errorf("%s: unexpected character %q", p, ch)
	}
}

func (l *Lexer) readString(startPos Pos) (Token, error) {
	l.advance() // opening quote
	var b strings.Builder
	for l.pos < len(l.src) {
		ch := l.advance()
		if ch == '"' {
			return Token{Kind: String, Text: b.String(), Pos: startPos}, nil
		}
		if ch == '\n' {
			return Token{}, fmt.Errorf("%s: unterminated string literal", startPos)
		}
		if ch == '\\' {
			if l.pos >= len(l.src) {
				return Token{}, fmt.Errorf("%s: unterminated escape sequence", startPos)
			}
			esc := l.advance()
			switch esc {
			case 'n':
				b.WriteByte('\n')
			case 'r':
				b.WriteByte('\r')
			case 't':
				b.WriteByte('\t')
			case '\\':
				b.WriteByte('\\')
			case '"':
				b.WriteByte('"')
			case '0':
				b.WriteByte(0)
			default:
				return Token{}, fmt.Errorf("%s: unknown escape sequence \\%c", startPos, esc)
			}
			continue
		}
		b.WriteByte(ch)
	}
	return Token{}, fmt.Errorf("%s: unterminated string literal", startPos)
}

func isIdentStart(ch byte) bool {
	return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_'
}

func isIdentPart(ch byte) bool {
	return isIdentStart(ch) || isDigit(ch)
}

func isDigit(ch byte) bool {
	return ch >= '0' && ch <= '9'
}

func isHexDigit(ch byte) bool {
	return isDigit(ch) || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')
}
