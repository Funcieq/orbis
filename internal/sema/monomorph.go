package sema

import (
	"strings"

	"github.com/Funcieq/orbis/internal/ast"
)

func mangleGeneric(base string, args []*Type) string {
	parts := make([]string, len(args))
	for i, a := range args {
		s := a.String()
		s = strings.ReplaceAll(s, "*", "ptr_")
		s = strings.ReplaceAll(s, " ", "_")
		parts[i] = s
	}
	return base + "__" + strings.Join(parts, "_")
}

func substTypeRef(ref *ast.TypeRef, subst map[string]*ast.TypeRef) *ast.TypeRef {
	if ref == nil {
		return nil
	}
	if ref.IsSlice {
		return &ast.TypeRef{IsSlice: true, Elem: substTypeRef(ref.Elem, subst), Pos: ref.Pos}
	}
	if ref.IsPtr {
		return &ast.TypeRef{
			IsPtr:    true,
			Volatile: ref.Volatile,
			Elem:     substTypeRef(ref.Elem, subst),
			Pos:      ref.Pos,
		}
	}
	if len(ref.TypeArgs) > 0 {
		newArgs := make([]*ast.TypeRef, len(ref.TypeArgs))
		for i, a := range ref.TypeArgs {
			newArgs[i] = substTypeRef(a, subst)
		}
		return &ast.TypeRef{Name: ref.Name, TypeArgs: newArgs, Pos: ref.Pos}
	}
	if rep, ok := subst[ref.Name]; ok {
		return rep
	}
	return &ast.TypeRef{Name: ref.Name, Pos: ref.Pos}
}

func typeToRef(t *Type) *ast.TypeRef {
	if t == nil {
		return nil
	}
	if t.Kind == KindArray {
		return &ast.TypeRef{IsSlice: true, Elem: typeToRef(t.Elem)}
	}
	if t.Kind == KindPtr {
		return &ast.TypeRef{IsPtr: true, Volatile: t.Volatile, Elem: typeToRef(t.Elem)}
	}
	return &ast.TypeRef{Name: t.Name}
}

func cloneFuncWithSubst(fn *ast.FuncDecl, newName string, subst map[string]*ast.TypeRef) *ast.FuncDecl {
	params := make([]ast.Param, len(fn.Params))
	for i, p := range fn.Params {
		params[i] = ast.Param{
			Name: p.Name,
			Type: substTypeRef(p.Type, subst),
			Pos:  p.Pos,
		}
	}
	var body *ast.Block
	if fn.Body != nil {
		body = cloneBlock(fn.Body, subst)
	}
	return &ast.FuncDecl{
		Attrs:  fn.Attrs,
		Name:   newName,
		Params: params,
		Ret:    substTypeRef(fn.Ret, subst),
		Body:   body,
		Pos:    fn.Pos,
	}
}

func cloneBlock(blk *ast.Block, subst map[string]*ast.TypeRef) *ast.Block {
	stmts := make([]ast.Stmt, len(blk.Stmts))
	for i, st := range blk.Stmts {
		stmts[i] = cloneStmt(st, subst)
	}
	return &ast.Block{Stmts: stmts, Pos: blk.Pos}
}

func cloneStmt(st ast.Stmt, subst map[string]*ast.TypeRef) ast.Stmt {
	switch s := st.(type) {
	case *ast.VarStmt:
		return &ast.VarStmt{
			Mutable: s.Mutable,
			Name:    s.Name,
			Type:    substTypeRef(s.Type, subst),
			Init:    cloneExpr(s.Init, subst),
			Pos:     s.Pos,
		}
	case *ast.AssignStmt:
		return &ast.AssignStmt{
			Target: cloneExpr(s.Target, subst),
			Value:  cloneExpr(s.Value, subst),
			Pos:    s.Pos,
		}
	case *ast.ReturnStmt:
		return &ast.ReturnStmt{Value: cloneExpr(s.Value, subst), Pos: s.Pos}
	case *ast.IfStmt:
		var elseBlk *ast.Block
		if s.Else != nil {
			elseBlk = cloneBlock(s.Else, subst)
		}
		return &ast.IfStmt{
			Cond: cloneExpr(s.Cond, subst),
			Then: cloneBlock(s.Then, subst),
			Else: elseBlk,
			Pos:  s.Pos,
		}
	case *ast.WhileStmt:
		return &ast.WhileStmt{
			Cond: cloneExpr(s.Cond, subst),
			Body: cloneBlock(s.Body, subst),
			Pos:  s.Pos,
		}
	case *ast.ForRangeStmt:
		return &ast.ForRangeStmt{
			Var:   s.Var,
			Start: cloneExpr(s.Start, subst),
			End:   cloneExpr(s.End, subst),
			Body:  cloneBlock(s.Body, subst),
			Pos:   s.Pos,
		}
	case *ast.ForEachStmt:
		return &ast.ForEachStmt{
			Var:      s.Var,
			Iterable: cloneExpr(s.Iterable, subst),
			Body:     cloneBlock(s.Body, subst),
			Pos:      s.Pos,
		}
	case *ast.MatchStmt:
		arms := make([]ast.MatchArm, len(s.Arms))
		for i, a := range s.Arms {
			arms[i] = ast.MatchArm{
				IsWildcard:  a.IsWildcard,
				IsResultArm: a.IsResultArm,
				IsResultOk:  a.IsResultOk,
				ResultBind:  a.ResultBind,
				Pattern:     cloneExpr(a.Pattern, subst),
				Body:        cloneBlock(a.Body, subst),
				Pos:         a.Pos,
			}
		}
		return &ast.MatchStmt{Subject: cloneExpr(s.Subject, subst), Arms: arms, Pos: s.Pos}
	case *ast.ExprStmt:
		return &ast.ExprStmt{Expr: cloneExpr(s.Expr, subst), Pos: s.Pos}
	case *ast.DeferStmt:
		return &ast.DeferStmt{Expr: cloneExpr(s.Expr, subst), Pos: s.Pos}
	default:
		return st
	}
}

func cloneExpr(expr ast.Expr, subst map[string]*ast.TypeRef) ast.Expr {
	if expr == nil {
		return nil
	}
	switch e := expr.(type) {
	case *ast.IntLit:
		return &ast.IntLit{Value: e.Value, Pos: e.Pos}
	case *ast.StringLit:
		return &ast.StringLit{Value: e.Value, Pos: e.Pos}
	case *ast.InterpExpr:
		parts := make([]ast.Expr, len(e.Parts))
		for i, p := range e.Parts {
			parts[i] = cloneExpr(p, subst)
		}
		return &ast.InterpExpr{Parts: parts, Pos: e.Pos}
	case *ast.BoolLit:
		return &ast.BoolLit{Value: e.Value, Pos: e.Pos}
	case *ast.NullLit:
		return &ast.NullLit{Pos: e.Pos}
	case *ast.Ident:
		return &ast.Ident{Name: e.Name, Pos: e.Pos}
	case *ast.NewExpr:
		args := make([]*ast.TypeRef, len(e.TypeArgs))
		for i, a := range e.TypeArgs {
			args[i] = substTypeRef(a, subst)
		}
		return &ast.NewExpr{TypeName: e.TypeName, TypeArgs: args, Pos: e.Pos}
	case *ast.ResultExpr:
		return &ast.ResultExpr{IsOk: e.IsOk, Value: cloneExpr(e.Value, subst), Pos: e.Pos}
	case *ast.FieldExpr:
		return &ast.FieldExpr{Object: cloneExpr(e.Object, subst), Field: e.Field, Pos: e.Pos}
	case *ast.ArrayLit:
		elems := make([]ast.Expr, len(e.Elems))
		for i, el := range e.Elems {
			elems[i] = cloneExpr(el, subst)
		}
		return &ast.ArrayLit{Elems: elems, Pos: e.Pos}
	case *ast.IndexExpr:
		return &ast.IndexExpr{Object: cloneExpr(e.Object, subst), Index: cloneExpr(e.Index, subst), Pos: e.Pos}
	case *ast.SliceExpr:
		return &ast.SliceExpr{Object: cloneExpr(e.Object, subst), Start: cloneExpr(e.Start, subst), End: cloneExpr(e.End, subst), Pos: e.Pos}
	case *ast.CallExpr:
		targs := make([]*ast.TypeRef, len(e.TypeArgs))
		for i, a := range e.TypeArgs {
			targs[i] = substTypeRef(a, subst)
		}
		args := make([]ast.Expr, len(e.Args))
		for i, a := range e.Args {
			args[i] = cloneExpr(a, subst)
		}
		return &ast.CallExpr{Callee: cloneExpr(e.Callee, subst), TypeArgs: targs, Args: args, Pos: e.Pos}
	case *ast.CastExpr:
		return &ast.CastExpr{Expr: cloneExpr(e.Expr, subst), Type: substTypeRef(e.Type, subst), Pos: e.Pos}
	case *ast.UnaryExpr:
		return &ast.UnaryExpr{Op: e.Op, Expr: cloneExpr(e.Expr, subst), Pos: e.Pos}
	case *ast.BinaryExpr:
		return &ast.BinaryExpr{Op: e.Op, Left: cloneExpr(e.Left, subst), Right: cloneExpr(e.Right, subst), Pos: e.Pos}
	default:
		return expr
	}
}
