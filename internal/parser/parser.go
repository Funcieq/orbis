package parser

import (
	"fmt"
	"strconv"
	"strings"

	"github.com/Funcieq/orbis/internal/ast"
	"github.com/Funcieq/orbis/internal/lexer"
)

// Parser is a recursive descent parser for Orbis source files.
type Parser struct {
	tokens []lexer.Token
	pos    int
}

// Parse tokenizes and parses an Orbis source string into an AST File.
func Parse(src string) (*ast.File, error) {
	toks, err := lexer.Tokenize(src)
	if err != nil {
		return nil, err
	}
	p := &Parser{tokens: toks}
	return p.parseFile()
}

func (p *Parser) cur() lexer.Token {
	if p.pos >= len(p.tokens) {
		return p.tokens[len(p.tokens)-1]
	}
	return p.tokens[p.pos]
}

func (p *Parser) advance() lexer.Token {
	t := p.cur()
	if p.pos < len(p.tokens)-1 {
		p.pos++
	}
	return t
}

func (p *Parser) expect(kind lexer.Kind) (lexer.Token, error) {
	t := p.cur()
	if t.Kind != kind {
		return lexer.Token{}, fmt.Errorf("%s: expected %s, got %s", t.Pos, kind, t.Kind)
	}
	return p.advance(), nil
}

func (p *Parser) skipSemicolons() {
	for p.cur().Kind == lexer.Semicolon {
		p.advance()
	}
}

func (p *Parser) parseFile() (*ast.File, error) {
	file := &ast.File{}
	p.skipSemicolons()
	if p.cur().Kind == lexer.Module {
		p.advance()
		name, err := p.expect(lexer.Ident)
		if err != nil {
			return nil, err
		}
		file.Module = name.Text
		p.skipSemicolons()
	}

	for p.cur().Kind == lexer.Import {
		p.advance()
		modName, err := p.expect(lexer.Ident)
		if err != nil {
			return nil, err
		}
		path := modName.Text
		for p.cur().Kind == lexer.Dot {
			p.advance()
			part, err := p.expect(lexer.Ident)
			if err != nil {
				return nil, err
			}
			path += "/" + part.Text
		}
		file.Imports = append(file.Imports, path)
		p.skipSemicolons()
	}

	for p.cur().Kind != lexer.EOF {
		decl, err := p.parseDecl()
		if err != nil {
			return nil, err
		}
		file.Decls = append(file.Decls, decl)
		p.skipSemicolons()
	}
	return file, nil
}

func (p *Parser) parseAttrs() ([]ast.Attr, error) {
	var attrs []ast.Attr
	for p.cur().Kind == lexer.At {
		atTok := p.advance()
		name, err := p.expect(lexer.Ident)
		if err != nil {
			return nil, err
		}
		attr := ast.Attr{Name: name.Text, Pos: atTok.Pos}
		if p.cur().Kind == lexer.LParen {
			p.advance()
			arg, err := p.expect(lexer.String)
			if err != nil {
				return nil, err
			}
			attr.Arg = arg.Text
			if _, err := p.expect(lexer.RParen); err != nil {
				return nil, err
			}
		}
		attrs = append(attrs, attr)
	}
	return attrs, nil
}

func (p *Parser) parseDecl() (ast.Decl, error) {
	attrs, err := p.parseAttrs()
	if err != nil {
		return nil, err
	}
	switch p.cur().Kind {
	case lexer.Fn:
		return p.parseFuncDecl(attrs, false)
	case lexer.Struct:
		return p.parseStructDecl(attrs)
	case lexer.Class:
		return p.parseClassDecl(attrs)
	case lexer.Enum:
		return p.parseEnumDecl(attrs)
	default:
		t := p.cur()
		return nil, fmt.Errorf("%s: expected top-level declaration, got %s", t.Pos, t.Kind)
	}
}

func (p *Parser) parseTypeParams() ([]string, error) {
	if p.cur().Kind != lexer.Lt {
		return nil, nil
	}
	p.advance()
	var params []string
	for {
		tok, err := p.expect(lexer.Ident)
		if err != nil {
			return nil, err
		}
		params = append(params, tok.Text)
		if p.cur().Kind != lexer.Comma {
			break
		}
		p.advance()
	}
	if _, err := p.expect(lexer.Gt); err != nil {
		return nil, err
	}
	return params, nil
}

func (p *Parser) parseTypeArgs() ([]*ast.TypeRef, error) {
	if p.cur().Kind != lexer.Lt {
		return nil, nil
	}
	p.advance()
	var args []*ast.TypeRef
	for {
		t, err := p.parseType()
		if err != nil {
			return nil, err
		}
		args = append(args, t)
		if p.cur().Kind != lexer.Comma {
			break
		}
		p.advance()
	}
	if _, err := p.expect(lexer.Gt); err != nil {
		return nil, err
	}
	return args, nil
}

// looksLikeGenericCall speculatively checks if `<Type, ...>(` follows the current position.
func (p *Parser) looksLikeGenericCall() bool {
	if p.cur().Kind != lexer.Lt {
		return false
	}
	saved := p.pos
	_, err := p.parseTypeArgs()
	ok := err == nil && p.cur().Kind == lexer.LParen
	p.pos = saved
	return ok
}

func (p *Parser) parseType() (*ast.TypeRef, error) {
	t := p.cur()
	if t.Kind == lexer.LBracket {
		p.advance()
		if _, err := p.expect(lexer.RBracket); err != nil {
			return nil, err
		}
		elem, err := p.parseType()
		if err != nil {
			return nil, err
		}
		return &ast.TypeRef{IsSlice: true, Elem: elem, Pos: t.Pos}, nil
	}
	if t.Kind == lexer.Star {
		p.advance()
		vol := false
		if p.cur().Kind == lexer.Volatile {
			p.advance()
			vol = true
		}
		elem, err := p.parseType()
		if err != nil {
			return nil, err
		}
		return &ast.TypeRef{IsPtr: true, Volatile: vol, Elem: elem, Pos: t.Pos}, nil
	}
	if t.Kind == lexer.Fn {
		p.advance()
		if _, err := p.expect(lexer.LParen); err != nil {
			return nil, err
		}
		var paramTypes []*ast.TypeRef
		if p.cur().Kind != lexer.RParen {
			for {
				pt, err := p.parseType()
				if err != nil {
					return nil, err
				}
				paramTypes = append(paramTypes, pt)
				if p.cur().Kind != lexer.Comma {
					break
				}
				p.advance()
			}
		}
		if _, err := p.expect(lexer.RParen); err != nil {
			return nil, err
		}
		var retType *ast.TypeRef
		if p.cur().Kind == lexer.Colon {
			p.advance()
			var err error
			retType, err = p.parseType()
			if err != nil {
				return nil, err
			}
		}
		return &ast.TypeRef{IsFunc: true, ParamTypes: paramTypes, RetType: retType, Pos: t.Pos}, nil
	}
	if t.Kind == lexer.Ident {
		p.advance()
		typeArgs, err := p.parseTypeArgs()
		if err != nil {
			return nil, err
		}
		return &ast.TypeRef{Name: t.Text, TypeArgs: typeArgs, Pos: t.Pos}, nil
	}
	return nil, fmt.Errorf("%s: expected type, got %s", t.Pos, t.Kind)
}

func (p *Parser) parseFuncDecl(attrs []ast.Attr, allowSelf bool) (*ast.FuncDecl, error) {
	fnTok, _ := p.expect(lexer.Fn)
	nameTok, err := p.expect(lexer.Ident)
	if err != nil {
		return nil, err
	}
	typeParams, err := p.parseTypeParams()
	if err != nil {
		return nil, err
	}
	if _, err := p.expect(lexer.LParen); err != nil {
		return nil, err
	}
	var params []ast.Param
	if p.cur().Kind != lexer.RParen {
		for {
			pn, err := p.expect(lexer.Ident)
			if err != nil {
				return nil, err
			}
			var pt *ast.TypeRef
			if allowSelf && len(params) == 0 && pn.Text == "self" && p.cur().Kind != lexer.Colon {
				// Implicit receiver type filled in by sema.
				pt = nil
			} else {
				if _, err := p.expect(lexer.Colon); err != nil {
					return nil, err
				}
				pt, err = p.parseType()
				if err != nil {
					return nil, err
				}
			}
			params = append(params, ast.Param{Name: pn.Text, Type: pt, Pos: pn.Pos})
			if p.cur().Kind != lexer.Comma {
				break
			}
			p.advance()
		}
	}
	if _, err := p.expect(lexer.RParen); err != nil {
		return nil, err
	}
	var ret *ast.TypeRef
	if p.cur().Kind == lexer.Colon {
		p.advance()
		ret, err = p.parseType()
		if err != nil {
			return nil, err
		}
	}
	var body *ast.Block
	if p.cur().Kind == lexer.LBrace {
		body, err = p.parseBlock()
		if err != nil {
			return nil, err
		}
	}
	return &ast.FuncDecl{
		Attrs:      attrs,
		Name:       nameTok.Text,
		TypeParams: typeParams,
		Params:     params,
		Ret:        ret,
		Body:       body,
		Pos:        fnTok.Pos,
	}, nil
}

func (p *Parser) parseTypeMembers() ([]ast.Field, []*ast.FuncDecl, error) {
	if _, err := p.expect(lexer.LBrace); err != nil {
		return nil, nil, err
	}
	var fields []ast.Field
	var methods []*ast.FuncDecl
	p.skipSemicolons()
	for p.cur().Kind != lexer.RBrace && p.cur().Kind != lexer.EOF {
		if p.cur().Kind == lexer.At || p.cur().Kind == lexer.Fn {
			attrs, err := p.parseAttrs()
			if err != nil {
				return nil, nil, err
			}
			m, err := p.parseFuncDecl(attrs, true)
			if err != nil {
				return nil, nil, err
			}
			methods = append(methods, m)
			p.skipSemicolons()
			continue
		}
		fn, err := p.expect(lexer.Ident)
		if err != nil {
			return nil, nil, err
		}
		if _, err := p.expect(lexer.Colon); err != nil {
			return nil, nil, err
		}
		ft, err := p.parseType()
		if err != nil {
			return nil, nil, err
		}
		fields = append(fields, ast.Field{Name: fn.Text, Type: ft, Pos: fn.Pos})
		if p.cur().Kind == lexer.Comma {
			p.advance()
		}
		p.skipSemicolons()
	}
	if _, err := p.expect(lexer.RBrace); err != nil {
		return nil, nil, err
	}
	return fields, methods, nil
}

func (p *Parser) parseStructDecl(attrs []ast.Attr) (*ast.StructDecl, error) {
	tok, _ := p.expect(lexer.Struct)
	name, err := p.expect(lexer.Ident)
	if err != nil {
		return nil, err
	}
	typeParams, err := p.parseTypeParams()
	if err != nil {
		return nil, err
	}
	fields, methods, err := p.parseTypeMembers()
	if err != nil {
		return nil, err
	}
	return &ast.StructDecl{Attrs: attrs, Name: name.Text, TypeParams: typeParams, Fields: fields, Methods: methods, Pos: tok.Pos}, nil
}

func (p *Parser) parseClassDecl(attrs []ast.Attr) (*ast.ClassDecl, error) {
	tok, _ := p.expect(lexer.Class)
	name, err := p.expect(lexer.Ident)
	if err != nil {
		return nil, err
	}
	typeParams, err := p.parseTypeParams()
	if err != nil {
		return nil, err
	}
	fields, methods, err := p.parseTypeMembers()
	if err != nil {
		return nil, err
	}
	return &ast.ClassDecl{Attrs: attrs, Name: name.Text, TypeParams: typeParams, Fields: fields, Methods: methods, Pos: tok.Pos}, nil
}

func (p *Parser) parseEnumDecl(attrs []ast.Attr) (*ast.EnumDecl, error) {
	tok, _ := p.expect(lexer.Enum)
	name, err := p.expect(lexer.Ident)
	if err != nil {
		return nil, err
	}
	var baseType *ast.TypeRef
	if p.cur().Kind == lexer.Colon {
		p.advance()
		baseType, err = p.parseType()
		if err != nil {
			return nil, err
		}
	}
	if _, err := p.expect(lexer.LBrace); err != nil {
		return nil, err
	}
	var variants []ast.EnumVariant
	p.skipSemicolons()
	for p.cur().Kind != lexer.RBrace && p.cur().Kind != lexer.EOF {
		vn, err := p.expect(lexer.Ident)
		if err != nil {
			return nil, err
		}
		v := ast.EnumVariant{Name: vn.Text, Pos: vn.Pos}
		if p.cur().Kind == lexer.Eq {
			p.advance()
			valTok, err := p.expect(lexer.Int)
			if err != nil {
				return nil, err
			}
			clean := strings.ReplaceAll(valTok.Text, "_", "")
			val, err := strconv.ParseUint(clean, 0, 64)
			if err != nil {
				return nil, fmt.Errorf("%s: invalid enum value %q: %w", valTok.Pos, valTok.Text, err)
			}
			v.HasValue = true
			v.Value = val
		}
		variants = append(variants, v)
		if p.cur().Kind == lexer.Comma {
			p.advance()
		}
		p.skipSemicolons()
	}
	if _, err := p.expect(lexer.RBrace); err != nil {
		return nil, err
	}
	return &ast.EnumDecl{Attrs: attrs, Name: name.Text, BaseType: baseType, Variants: variants, Pos: tok.Pos}, nil
}

func (p *Parser) parseBlock() (*ast.Block, error) {
	lbrace, err := p.expect(lexer.LBrace)
	if err != nil {
		return nil, err
	}
	blk := &ast.Block{Pos: lbrace.Pos}
	p.skipSemicolons()
	for p.cur().Kind != lexer.RBrace && p.cur().Kind != lexer.EOF {
		st, err := p.parseStmt()
		if err != nil {
			return nil, err
		}
		blk.Stmts = append(blk.Stmts, st)
		p.skipSemicolons()
	}
	if _, err := p.expect(lexer.RBrace); err != nil {
		return nil, err
	}
	return blk, nil
}

func (p *Parser) parseStmt() (ast.Stmt, error) {
	switch p.cur().Kind {
	case lexer.Let, lexer.Var:
		tok := p.advance()
		name, err := p.expect(lexer.Ident)
		if err != nil {
			return nil, err
		}
		var typ *ast.TypeRef
		if p.cur().Kind == lexer.Colon {
			p.advance()
			typ, err = p.parseType()
			if err != nil {
				return nil, err
			}
		}
		var initExpr ast.Expr
		if p.cur().Kind == lexer.Eq {
			p.advance()
			initExpr, err = p.parseExpr()
			if err != nil {
				return nil, err
			}
		} else if !(tok.Kind == lexer.Var && typ != nil) {
			if _, err := p.expect(lexer.Eq); err != nil {
				return nil, err
			}
		}
		return &ast.VarStmt{
			Mutable: tok.Kind == lexer.Var,
			Name:    name.Text,
			Type:    typ,
			Init:    initExpr,
			Pos:     tok.Pos,
		}, nil

	case lexer.If:
		tok := p.advance()
		cond, err := p.parseExpr()
		if err != nil {
			return nil, err
		}
		thenBlk, err := p.parseBlock()
		if err != nil {
			return nil, err
		}
		var elseBlk *ast.Block
		if p.cur().Kind == lexer.Else {
			elseTok := p.advance()
			if p.cur().Kind == lexer.If {
				nested, err := p.parseStmt()
				if err != nil {
					return nil, err
				}
				elseBlk = &ast.Block{Stmts: []ast.Stmt{nested}, Pos: elseTok.Pos}
			} else {
				elseBlk, err = p.parseBlock()
				if err != nil {
					return nil, err
				}
			}
		}
		return &ast.IfStmt{Cond: cond, Then: thenBlk, Else: elseBlk, Pos: tok.Pos}, nil

	case lexer.While:
		tok := p.advance()
		cond, err := p.parseExpr()
		if err != nil {
			return nil, err
		}
		body, err := p.parseBlock()
		if err != nil {
			return nil, err
		}
		return &ast.WhileStmt{Cond: cond, Body: body, Pos: tok.Pos}, nil

	case lexer.For:
		tok := p.advance()
		varTok, err := p.expect(lexer.Ident)
		if err != nil {
			return nil, err
		}
		if _, err := p.expect(lexer.In); err != nil {
			return nil, err
		}
		startExpr, err := p.parseExpr()
		if err != nil {
			return nil, err
		}
		if p.cur().Kind == lexer.DotDot {
			p.advance()
			endExpr, err := p.parseExpr()
			if err != nil {
				return nil, err
			}
			body, err := p.parseBlock()
			if err != nil {
				return nil, err
			}
			return &ast.ForRangeStmt{Var: varTok.Text, Start: startExpr, End: endExpr, Body: body, Pos: tok.Pos}, nil
		}
		body, err := p.parseBlock()
		if err != nil {
			return nil, err
		}
		return &ast.ForEachStmt{Var: varTok.Text, Iterable: startExpr, Body: body, Pos: tok.Pos}, nil

	case lexer.Match:
		tok := p.advance()
		subj, err := p.parseExpr()
		if err != nil {
			return nil, err
		}
		if _, err := p.expect(lexer.LBrace); err != nil {
			return nil, err
		}
		var arms []ast.MatchArm
		p.skipSemicolons()
		for p.cur().Kind != lexer.RBrace && p.cur().Kind != lexer.EOF {
			armPos := p.cur().Pos
			var arm ast.MatchArm
			arm.Pos = armPos
			if p.cur().Kind == lexer.Ident && p.cur().Text == "_" {
				p.advance()
				arm.IsWildcard = true
			} else if p.cur().Kind == lexer.Ident && (p.cur().Text == "Ok" || p.cur().Text == "Err") &&
				p.pos+1 < len(p.tokens) && p.tokens[p.pos+1].Kind == lexer.LParen {
				arm.IsResultArm = true
				arm.IsResultOk = p.cur().Text == "Ok"
				p.advance() // Ok/Err
				p.advance() // '('
				bindTok, err := p.expect(lexer.Ident)
				if err != nil {
					return nil, err
				}
				arm.ResultBind = bindTok.Text
				if _, err := p.expect(lexer.RParen); err != nil {
					return nil, err
				}
			} else {
				pat, err := p.parseExpr()
				if err != nil {
					return nil, err
				}
				arm.Pattern = pat
			}
			if _, err := p.expect(lexer.FatArrow); err != nil {
				return nil, err
			}
			body, err := p.parseBlock()
			if err != nil {
				return nil, err
			}
			arm.Body = body
			arms = append(arms, arm)
			if p.cur().Kind == lexer.Comma {
				p.advance()
			}
			p.skipSemicolons()
		}
		if _, err := p.expect(lexer.RBrace); err != nil {
			return nil, err
		}
		return &ast.MatchStmt{Subject: subj, Arms: arms, Pos: tok.Pos}, nil

	case lexer.Defer:
		tok := p.advance()
		expr, err := p.parseExpr()
		if err != nil {
			return nil, err
		}
		return &ast.DeferStmt{Expr: expr, Pos: tok.Pos}, nil

	case lexer.Return:
		tok := p.advance()
		var val ast.Expr
		if p.cur().Kind != lexer.RBrace && p.cur().Kind != lexer.Semicolon && p.cur().Kind != lexer.EOF {
			var err error
			val, err = p.parseExpr()
			if err != nil {
				return nil, err
			}
		}
		return &ast.ReturnStmt{Value: val, Pos: tok.Pos}, nil

	default:
		pos := p.cur().Pos
		expr, err := p.parseExpr()
		if err != nil {
			return nil, err
		}
		if p.cur().Kind == lexer.Eq {
			eqTok := p.advance()
			val, err := p.parseExpr()
			if err != nil {
				return nil, err
			}
			return &ast.AssignStmt{Target: expr, Value: val, Pos: eqTok.Pos}, nil
		}
		if p.cur().Kind == lexer.PlusEq || p.cur().Kind == lexer.MinusEq {
			opTok := p.advance()
			val, err := p.parseExpr()
			if err != nil {
				return nil, err
			}
			binOp := lexer.Plus
			if opTok.Kind == lexer.MinusEq {
				binOp = lexer.Minus
			}
			return &ast.AssignStmt{
				Target: expr,
				Value:  &ast.BinaryExpr{Op: binOp, Left: expr, Right: val, Pos: opTok.Pos},
				Pos:    opTok.Pos,
			}, nil
		}
		return &ast.ExprStmt{Expr: expr, Pos: pos}, nil
	}
}

func (p *Parser) parseExpr() (ast.Expr, error) {
	return p.parseBinary(1)
}

func binaryPrec(k lexer.Kind) int {
	switch k {
	case lexer.PipePipe:
		return 1
	case lexer.AmpAmp:
		return 2
	case lexer.Pipe:
		return 3
	case lexer.Caret:
		return 4
	case lexer.Amp:
		return 5
	case lexer.EqEq, lexer.BangEq:
		return 6
	case lexer.Lt, lexer.LtEq, lexer.Gt, lexer.GtEq:
		return 7
	case lexer.LtLt, lexer.GtGt:
		return 8
	case lexer.Plus, lexer.Minus:
		return 9
	case lexer.Star, lexer.Slash, lexer.Percent:
		return 10
	default:
		return 0
	}
}

func (p *Parser) parseBinary(minPrec int) (ast.Expr, error) {
	left, err := p.parseCast()
	if err != nil {
		return nil, err
	}
	for {
		// Treat a leading '*' on a new line as the start of a dereference statement (*ptr = ...),
		// not binary multiplication continuing the previous line.
		if p.cur().Kind == lexer.Star && p.pos > 0 && p.cur().Pos.Line > p.tokens[p.pos-1].Pos.Line {
			break
		}
		prec := binaryPrec(p.cur().Kind)
		if prec < minPrec {
			break
		}
		op := p.advance()
		right, err := p.parseBinary(prec + 1)
		if err != nil {
			return nil, err
		}
		left = &ast.BinaryExpr{Op: op.Kind, Left: left, Right: right, Pos: op.Pos}
	}
	return left, nil
}

func (p *Parser) parseCast() (ast.Expr, error) {
	expr, err := p.parseUnary()
	if err != nil {
		return nil, err
	}
	for p.cur().Kind == lexer.As {
		asTok := p.advance()
		t, err := p.parseType()
		if err != nil {
			return nil, err
		}
		expr = &ast.CastExpr{Expr: expr, Type: t, Pos: asTok.Pos}
	}
	return expr, nil
}

func (p *Parser) parseUnary() (ast.Expr, error) {
	switch p.cur().Kind {
	case lexer.Minus, lexer.Bang, lexer.Star, lexer.Amp:
		op := p.advance()
		e, err := p.parseUnary()
		if err != nil {
			return nil, err
		}
		return &ast.UnaryExpr{Op: op.Kind, Expr: e, Pos: op.Pos}, nil
	default:
		return p.parsePostfix()
	}
}

func (p *Parser) parsePostfix() (ast.Expr, error) {
	expr, err := p.parsePrimary()
	if err != nil {
		return nil, err
	}
	for {
		switch p.cur().Kind {
		case lexer.LBracket:
			lb := p.advance()
			idx, err := p.parseExpr()
			if err != nil {
				return nil, err
			}
			if p.cur().Kind == lexer.DotDot {
				p.advance()
				endExpr, err := p.parseExpr()
				if err != nil {
					return nil, err
				}
				if _, err := p.expect(lexer.RBracket); err != nil {
					return nil, err
				}
				expr = &ast.SliceExpr{Object: expr, Start: idx, End: endExpr, Pos: lb.Pos}
				continue
			}
			if _, err := p.expect(lexer.RBracket); err != nil {
				return nil, err
			}
			expr = &ast.IndexExpr{Object: expr, Index: idx, Pos: lb.Pos}
		case lexer.Dot:
			dotTok := p.advance()
			name, err := p.expect(lexer.Ident)
			if err != nil {
				return nil, err
			}
			expr = &ast.FieldExpr{Object: expr, Field: name.Text, Pos: dotTok.Pos}
		case lexer.Lt:
			if !p.looksLikeGenericCall() {
				return expr, nil
			}
			typeArgs, err := p.parseTypeArgs()
			if err != nil {
				return nil, err
			}
			lp, err := p.expect(lexer.LParen)
			if err != nil {
				return nil, err
			}
			var args []ast.Expr
			if p.cur().Kind != lexer.RParen {
				for {
					a, err := p.parseExpr()
					if err != nil {
						return nil, err
					}
					args = append(args, a)
					if p.cur().Kind != lexer.Comma {
						break
					}
					p.advance()
				}
			}
			if _, err := p.expect(lexer.RParen); err != nil {
				return nil, err
			}
			expr = &ast.CallExpr{Callee: expr, TypeArgs: typeArgs, Args: args, Pos: lp.Pos}
		case lexer.LParen:
			lp := p.advance()
			var args []ast.Expr
			if p.cur().Kind != lexer.RParen {
				for {
					a, err := p.parseExpr()
					if err != nil {
						return nil, err
					}
					args = append(args, a)
					if p.cur().Kind != lexer.Comma {
						break
					}
					p.advance()
				}
			}
			if _, err := p.expect(lexer.RParen); err != nil {
				return nil, err
			}
			expr = &ast.CallExpr{Callee: expr, Args: args, Pos: lp.Pos}
		default:
			return expr, nil
		}
	}
}

func parseInterpString(raw string, startPos lexer.Pos) (ast.Expr, error) {
	var parts []ast.Expr
	var lit strings.Builder
	flushLit := func() {
		if lit.Len() > 0 {
			parts = append(parts, &ast.StringLit{Value: lit.String(), Pos: startPos})
			lit.Reset()
		}
	}

	i := 0
	for i < len(raw) {
		ch := raw[i]
		if ch == '{' {
			flushLit()
			i++
			depth := 1
			exprStart := i
			for i < len(raw) && depth > 0 {
				if raw[i] == '{' {
					depth++
				} else if raw[i] == '}' {
					depth--
				}
				if depth > 0 {
					i++
				}
			}
			if depth != 0 {
				return nil, fmt.Errorf("%s: unterminated '{' in interpolated string", startPos)
			}
			exprSrc := strings.TrimSpace(raw[exprStart:i])
			if exprSrc == "" {
				return nil, fmt.Errorf("%s: empty interpolation expression '{}'", startPos)
			}
			toks, err := lexer.Tokenize(exprSrc)
			if err != nil {
				return nil, fmt.Errorf("%s: %w", startPos, err)
			}
			sub := &Parser{tokens: toks}
			ex, err := sub.parseExpr()
			if err != nil {
				return nil, fmt.Errorf("%s: %w", startPos, err)
			}
			if sub.cur().Kind != lexer.EOF {
				return nil, fmt.Errorf("%s: unexpected token %s in interpolation", startPos, sub.cur().Kind)
			}
			parts = append(parts, ex)
			i++ // skip '}'
			continue
		}
		lit.WriteByte(ch)
		i++
	}
	flushLit()
	if len(parts) == 1 {
		return parts[0], nil
	}
	return &ast.InterpExpr{Parts: parts, Pos: startPos}, nil
}

func (p *Parser) parsePrimary() (ast.Expr, error) {
	t := p.cur()
	switch t.Kind {
	case lexer.Int:
		p.advance()
		clean := strings.ReplaceAll(t.Text, "_", "")
		v, err := strconv.ParseUint(clean, 0, 64)
		if err != nil {
			return nil, fmt.Errorf("%s: invalid integer literal %q: %w", t.Pos, t.Text, err)
		}
		return &ast.IntLit{Value: v, Pos: t.Pos}, nil
	case lexer.String:
		p.advance()
		if !strings.ContainsRune(t.Text, '{') {
			return &ast.StringLit{Value: t.Text, Pos: t.Pos}, nil
		}
		return parseInterpString(t.Text, t.Pos)
	case lexer.True:
		p.advance()
		return &ast.BoolLit{Value: true, Pos: t.Pos}, nil
	case lexer.False:
		p.advance()
		return &ast.BoolLit{Value: false, Pos: t.Pos}, nil
	case lexer.Null:
		p.advance()
		return &ast.NullLit{Pos: t.Pos}, nil
	case lexer.Ident:
		if (t.Text == "Ok" || t.Text == "Err") && p.pos+1 < len(p.tokens) && p.tokens[p.pos+1].Kind == lexer.LParen {
			isOk := t.Text == "Ok"
			p.advance()
			p.advance() // '('
			val, err := p.parseExpr()
			if err != nil {
				return nil, err
			}
			if _, err := p.expect(lexer.RParen); err != nil {
				return nil, err
			}
			return &ast.ResultExpr{IsOk: isOk, Value: val, Pos: t.Pos}, nil
		}
		p.advance()
		return &ast.Ident{Name: t.Text, Pos: t.Pos}, nil
	case lexer.New:
		p.advance()
		name, err := p.expect(lexer.Ident)
		if err != nil {
			return nil, err
		}
		typeArgs, err := p.parseTypeArgs()
		if err != nil {
			return nil, err
		}
		if _, err := p.expect(lexer.LParen); err != nil {
			return nil, err
		}
		if _, err := p.expect(lexer.RParen); err != nil {
			return nil, err
		}
		return &ast.NewExpr{TypeName: name.Text, TypeArgs: typeArgs, Pos: t.Pos}, nil
	case lexer.LBracket:
		lb := p.advance()
		var elems []ast.Expr
		if p.cur().Kind != lexer.RBracket {
			for {
				el, err := p.parseExpr()
				if err != nil {
					return nil, err
				}
				elems = append(elems, el)
				if p.cur().Kind != lexer.Comma {
					break
				}
				p.advance()
			}
		}
		if _, err := p.expect(lexer.RBracket); err != nil {
			return nil, err
		}
		return &ast.ArrayLit{Elems: elems, Pos: lb.Pos}, nil
	case lexer.LParen:
		p.advance()
		expr, err := p.parseExpr()
		if err != nil {
			return nil, err
		}
		if _, err := p.expect(lexer.RParen); err != nil {
			return nil, err
		}
		return expr, nil
	default:
		return nil, fmt.Errorf("%s: unexpected token %s in expression", t.Pos, t.Kind)
	}
}
