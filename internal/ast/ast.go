package ast

import "github.com/Funcieq/orbis/internal/lexer"

// File is a parsed Orbis source file.
type File struct {
	Module  string
	Imports []string
	Decls   []Decl
	Deps    []*File // resolved imported modules (populated by loader)
}

// Attr represents an @attribute attached to a declaration.
type Attr struct {
	Name string
	Arg  string // optional string argument, e.g. @extern("sym")
	Pos  lexer.Pos
}

// TypeRef is a syntactic type reference.
type TypeRef struct {
	Name       string
	TypeArgs   []*TypeRef
	IsPtr      bool
	IsSlice    bool
	IsFunc     bool
	ParamTypes []*TypeRef
	RetType    *TypeRef
	Volatile   bool
	Elem       *TypeRef
	Pos        lexer.Pos
}

func (t *TypeRef) String() string {
	if t == nil {
		return "void"
	}
	if t.IsFunc {
		s := "fn("
		for i, p := range t.ParamTypes {
			if i > 0 {
				s += ", "
			}
			s += p.String()
		}
		s += "): "
		if t.RetType != nil {
			s += t.RetType.String()
		} else {
			s += "void"
		}
		return s
	}
	if t.IsSlice {
		return "[]" + t.Elem.String()
	}
	if t.IsPtr {
		if t.Volatile {
			return "*volatile " + t.Elem.String()
		}
		return "*" + t.Elem.String()
	}
	if len(t.TypeArgs) > 0 {
		s := t.Name + "<"
		for i, a := range t.TypeArgs {
			if i > 0 {
				s += ", "
			}
			s += a.String()
		}
		return s + ">"
	}
	return t.Name
}

// Decl is a top-level declaration.
type Decl interface {
	declNode()
	GetAttrs() []Attr
	GetPos() lexer.Pos
}

// Field is a struct or class field declaration.
type Field struct {
	Name string
	Type *TypeRef
	Pos  lexer.Pos
}

// Param is a function parameter declaration.
type Param struct {
	Name string
	Type *TypeRef
	Pos  lexer.Pos
}

// FuncDecl represents a function declaration (or @extern prototype).
type FuncDecl struct {
	Attrs      []Attr
	Name       string
	TypeParams []string
	Params     []Param
	Ret        *TypeRef // nil means void
	Body       *Block   // nil for @extern functions
	Pos        lexer.Pos
}

func (*FuncDecl) declNode()          {}
func (f *FuncDecl) GetAttrs() []Attr { return f.Attrs }
func (f *FuncDecl) GetPos() lexer.Pos {
	return f.Pos
}

// StructDecl represents an unmanaged value struct type.
type StructDecl struct {
	Attrs      []Attr
	Name       string
	TypeParams []string
	Fields     []Field
	Methods    []*FuncDecl
	Pos        lexer.Pos
}

func (*StructDecl) declNode()          {}
func (s *StructDecl) GetAttrs() []Attr { return s.Attrs }
func (s *StructDecl) GetPos() lexer.Pos {
	return s.Pos
}

// ClassDecl represents a GC-managed reference class type.
type ClassDecl struct {
	Attrs      []Attr
	Name       string
	TypeParams []string
	Fields     []Field
	Methods    []*FuncDecl
	Pos        lexer.Pos
}

func (*ClassDecl) declNode()          {}
func (c *ClassDecl) GetAttrs() []Attr { return c.Attrs }
func (c *ClassDecl) GetPos() lexer.Pos {
	return c.Pos
}

// EnumVariant is a single named variant inside an enum declaration.
type EnumVariant struct {
	Name     string
	HasValue bool
	Value    uint64
	Pos      lexer.Pos
}

// EnumDecl represents a strongly-typed integer enum declaration.
type EnumDecl struct {
	Attrs    []Attr
	Name     string
	BaseType *TypeRef // optional backing integer type (defaults to i32)
	Variants []EnumVariant
	Pos      lexer.Pos
}

func (*EnumDecl) declNode()          {}
func (e *EnumDecl) GetAttrs() []Attr { return e.Attrs }
func (e *EnumDecl) GetPos() lexer.Pos {
	return e.Pos
}

// Block is a braced list of statements.
type Block struct {
	Stmts []Stmt
	Pos   lexer.Pos
}

// Stmt is a statement node.
type Stmt interface {
	stmtNode()
}

// VarStmt represents `let name[: Type] = expr` or `var name[: Type] = expr`.
type VarStmt struct {
	Mutable bool
	Name    string
	Type    *TypeRef // optional
	Init    Expr
	Pos     lexer.Pos
}

func (*VarStmt) stmtNode() {}

// AssignStmt represents `target = value`.
type AssignStmt struct {
	Target Expr
	Value  Expr
	Pos    lexer.Pos
}

func (*AssignStmt) stmtNode() {}

// ReturnStmt represents `return [value]`.
type ReturnStmt struct {
	Value Expr // optional
	Pos   lexer.Pos
}

func (*ReturnStmt) stmtNode() {}

// IfStmt represents `if cond { ... } [else { ... }]`.
type IfStmt struct {
	Cond Expr
	Then *Block
	Else *Block // optional
	Pos  lexer.Pos
}

func (*IfStmt) stmtNode() {}

// WhileStmt represents `while cond { ... }`.
type WhileStmt struct {
	Cond Expr
	Body *Block
	Pos  lexer.Pos
}

func (*WhileStmt) stmtNode() {}

// ForRangeStmt represents `for var in start..end { ... }`.
type ForRangeStmt struct {
	Var   string
	Start Expr
	End   Expr
	Body  *Block
	Pos   lexer.Pos
}

func (*ForRangeStmt) stmtNode() {}

// ForEachStmt represents `for var in collection { ... }` for []T or List<T>.
type ForEachStmt struct {
	Var      string
	Iterable Expr
	Body     *Block
	Pos      lexer.Pos
}

func (*ForEachStmt) stmtNode() {}

// MatchArm is a single arm of a `match` statement.
type MatchArm struct {
	IsWildcard  bool
	IsResultArm bool
	IsResultOk  bool
	ResultBind  string
	Pattern     Expr
	Body        *Block
	Pos         lexer.Pos
}

// MatchStmt represents `match subject { pat => { ... }, _ => { ... } }`.
type MatchStmt struct {
	Subject Expr
	Arms    []MatchArm
	Pos     lexer.Pos
}

func (*MatchStmt) stmtNode() {}

// ExprStmt evaluates an expression for its side effects.
type ExprStmt struct {
	Expr Expr
	Pos  lexer.Pos
}

func (*ExprStmt) stmtNode() {}

// DeferStmt schedules an expression to run in LIFO order before function return.
type DeferStmt struct {
	Expr Expr
	Pos  lexer.Pos
}

func (*DeferStmt) stmtNode() {}

// Expr is an expression node.
type Expr interface {
	exprNode()
	GetPos() lexer.Pos
}

// IntLit is an integer literal.
type IntLit struct {
	Value uint64
	Pos   lexer.Pos
}

func (*IntLit) exprNode()          {}
func (e *IntLit) GetPos() lexer.Pos { return e.Pos }

// StringLit is a string literal.
type StringLit struct {
	Value string
	Pos   lexer.Pos
}

func (*StringLit) exprNode()          {}
func (e *StringLit) GetPos() lexer.Pos { return e.Pos }

// InterpExpr is an interpolated string literal such as `"RAM: {mb} MiB"`.
type InterpExpr struct {
	Parts []Expr
	Pos   lexer.Pos
}

func (*InterpExpr) exprNode()          {}
func (e *InterpExpr) GetPos() lexer.Pos { return e.Pos }

// BoolLit is a boolean literal.
type BoolLit struct {
	Value bool
	Pos   lexer.Pos
}

func (*BoolLit) exprNode()          {}
func (e *BoolLit) GetPos() lexer.Pos { return e.Pos }

// NullLit is the `null` pointer/reference literal.
type NullLit struct {
	Pos lexer.Pos
}

func (*NullLit) exprNode()          {}
func (e *NullLit) GetPos() lexer.Pos { return e.Pos }

// Ident is a variable or function identifier expression.
type Ident struct {
	Name string
	Pos  lexer.Pos
}

func (*Ident) exprNode()          {}
func (e *Ident) GetPos() lexer.Pos { return e.Pos }

// NewExpr allocates a GC-managed class instance: `new ClassName[<Args>]()`.
type NewExpr struct {
	TypeName string
	TypeArgs []*TypeRef
	Pos      lexer.Pos
}

func (*NewExpr) exprNode()          {}
func (e *NewExpr) GetPos() lexer.Pos { return e.Pos }

// ResultExpr constructs a Result<T, E> value: `Ok(val)` or `Err(err)`.
type ResultExpr struct {
	IsOk  bool
	Value Expr
	Pos   lexer.Pos
}

func (*ResultExpr) exprNode()          {}
func (e *ResultExpr) GetPos() lexer.Pos { return e.Pos }

// FieldExpr accesses a field on a struct or class instance: `obj.field`.
type FieldExpr struct {
	Object Expr
	Field  string
	Pos    lexer.Pos
}

func (*FieldExpr) exprNode()          {}
func (e *FieldExpr) GetPos() lexer.Pos { return e.Pos }

// ArrayLit constructs a GC-managed array literal: `[e1, e2, ...]`.
type ArrayLit struct {
	Elems []Expr
	Pos   lexer.Pos
}

func (*ArrayLit) exprNode()          {}
func (e *ArrayLit) GetPos() lexer.Pos { return e.Pos }

// IndexExpr indexes into an array: `obj[index]`.
type IndexExpr struct {
	Object Expr
	Index  Expr
	Pos    lexer.Pos
}

func (*IndexExpr) exprNode()          {}
func (e *IndexExpr) GetPos() lexer.Pos { return e.Pos }

// SliceExpr slices an array: `obj[start..end]`.
type SliceExpr struct {
	Object Expr
	Start  Expr
	End    Expr
	Pos    lexer.Pos
}

func (*SliceExpr) exprNode()          {}
func (e *SliceExpr) GetPos() lexer.Pos { return e.Pos }

// CallExpr represents a function call: `callee[<TypeArgs>](args...)`.
type CallExpr struct {
	Callee   Expr
	TypeArgs []*TypeRef
	Args     []Expr
	Pos      lexer.Pos
}

func (*CallExpr) exprNode()          {}
func (e *CallExpr) GetPos() lexer.Pos { return e.Pos }

// CastExpr represents `expr as Type`.
type CastExpr struct {
	Expr Expr
	Type *TypeRef
	Pos  lexer.Pos
}

func (*CastExpr) exprNode()          {}
func (e *CastExpr) GetPos() lexer.Pos { return e.Pos }

// UnaryExpr represents a prefix unary expression (`-`, `!`, `*`, `&`).
type UnaryExpr struct {
	Op   lexer.Kind
	Expr Expr
	Pos  lexer.Pos
}

func (*UnaryExpr) exprNode()          {}
func (e *UnaryExpr) GetPos() lexer.Pos { return e.Pos }

// BinaryExpr represents an infix binary expression.
type BinaryExpr struct {
	Op    lexer.Kind
	Left  Expr
	Right Expr
	Pos   lexer.Pos
}

func (*BinaryExpr) exprNode()          {}
func (e *BinaryExpr) GetPos() lexer.Pos { return e.Pos }

// HasAttr reports whether an attribute list contains the given name.
func HasAttr(attrs []Attr, name string) (Attr, bool) {
	for _, a := range attrs {
		if a.Name == name {
			return a, true
		}
	}
	return Attr{}, false
}
