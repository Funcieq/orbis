package sema

import (
	"fmt"

	"github.com/Funcieq/orbis/internal/ast"
	"github.com/Funcieq/orbis/internal/lexer"
)

// TypeKind distinguishes categories of types in Orbis.
type TypeKind int

const (
	KindVoid TypeKind = iota
	KindBool
	KindInt
	KindString
	KindPtr
	KindStruct
	KindClass
	KindEnum
	KindResult
	KindArray
	KindList
	KindFunc
)

// Type is a resolved semantic type.
type Type struct {
	Kind       TypeKind
	Name       string
	Size       int
	Align      int
	Signed     bool
	Volatile   bool
	Elem       *Type
	Fields     []FieldInfo
	Methods    map[string]*FuncInfo
	EnumValues map[string]uint64
	OkType     *Type
	ErrType    *Type
	FuncParams []*Type
	FuncRet    *Type
	Packed     bool
}

// FieldInfo describes a single resolved struct or class field.
type FieldInfo struct {
	Name   string
	Type   *Type
	Offset int
}

// IsGC reports whether values of this type are GC-managed heap references.
func (t *Type) IsGC() bool {
	return t != nil && (t.Kind == KindClass || t.Kind == KindResult || t.Kind == KindArray || t.Kind == KindList)
}

// IsInteger reports whether values of this type are integer primitives.
func (t *Type) IsInteger() bool {
	return t != nil && t.Kind == KindInt
}

// IsPointerLike reports whether values of this type are pointers, strings, or classes.
func (t *Type) IsPointerLike() bool {
	return t != nil && (t.Kind == KindPtr || t.Kind == KindString || t.Kind == KindClass || t.Kind == KindResult || t.Kind == KindArray || t.Kind == KindList || t.Kind == KindFunc)
}

func (t *Type) FieldByName(name string) (FieldInfo, bool) {
	for _, f := range t.Fields {
		if f.Name == name {
			return f, true
		}
	}
	return FieldInfo{}, false
}

func (t *Type) Equal(other *Type) bool {
	if t == other {
		return true
	}
	if t == nil || other == nil {
		return false
	}
	if t.Kind != other.Kind {
		return false
	}
	switch t.Kind {
	case KindPtr, KindArray, KindList:
		return t.Elem.Equal(other.Elem)
	case KindInt:
		return t.Size == other.Size && t.Signed == other.Signed
	case KindStruct, KindClass, KindEnum, KindResult:
		return t.Name == other.Name
	case KindFunc:
		if len(t.FuncParams) != len(other.FuncParams) {
			return false
		}
		for i := range t.FuncParams {
			if !t.FuncParams[i].Equal(other.FuncParams[i]) {
				return false
			}
		}
		return t.FuncRet.Equal(other.FuncRet)
	default:
		return true
	}
}

func (t *Type) String() string {
	if t == nil {
		return "void"
	}
	if t.Kind == KindFunc {
		s := "fn("
		for i, p := range t.FuncParams {
			if i > 0 {
				s += ", "
			}
			s += p.String()
		}
		return s + "): " + t.FuncRet.String()
	}
	if t.Kind == KindArray {
		return "[]" + t.Elem.String()
	}
	if t.Kind == KindPtr {
		if t.Volatile {
			return "*volatile " + t.Elem.String()
		}
		return "*" + t.Elem.String()
	}
	return t.Name
}

// GCPointerOffsets returns the byte offsets of all GC-managed reference fields in a class.
func (t *Type) GCPointerOffsets() []int {
	var offsets []int
	for _, f := range t.Fields {
		if f.Type.Kind == KindClass {
			offsets = append(offsets, f.Offset)
		}
	}
	return offsets
}

// Builtin primitive types (x86_64 LP64).
var (
	VoidType   = &Type{Kind: KindVoid, Name: "void", Size: 0, Align: 1}
	BoolType   = &Type{Kind: KindBool, Name: "bool", Size: 1, Align: 1}
	I32Type    = &Type{Kind: KindInt, Name: "i32", Size: 4, Align: 4, Signed: true}
	I64Type    = &Type{Kind: KindInt, Name: "i64", Size: 8, Align: 8, Signed: true}
	U8Type     = &Type{Kind: KindInt, Name: "u8", Size: 1, Align: 1, Signed: false}
	U16Type    = &Type{Kind: KindInt, Name: "u16", Size: 2, Align: 2, Signed: false}
	U32Type    = &Type{Kind: KindInt, Name: "u32", Size: 4, Align: 4, Signed: false}
	U64Type    = &Type{Kind: KindInt, Name: "u64", Size: 8, Align: 8, Signed: false}
	UsizeType  = &Type{Kind: KindInt, Name: "usize", Size: 8, Align: 8, Signed: false}
	StringType = &Type{Kind: KindString, Name: "string", Size: 8, Align: 8}
)

// FuncInfo describes a resolved function declaration.
type FuncInfo struct {
	Decl       *ast.FuncDecl
	Symbol     string // exported or extern C symbol name
	Params     []*Type
	Ret        *Type
	IsNoGC     bool
	IsEntry    bool
	IsSyscall  bool
	IsApEntry  bool
	IsExtern   bool
	HasGCLocal bool // true if any param or local variable is a GC class reference
}

// CheckedFile is the semantic analysis output consumed by code generation.
type CheckedFile struct {
	File        *ast.File
	Types       map[string]*Type
	Classes     []*Type
	Funcs       map[string]*FuncInfo
	Modules     map[string]map[string]*FuncInfo
	FuncOrder   []*FuncInfo
	ExprTypes   map[ast.Expr]*Type
	VarTypes    map[*ast.VarStmt]*Type
	MethodCalls map[*ast.CallExpr]*FuncInfo
	ModuleCalls map[*ast.CallExpr]*FuncInfo
	EnumConsts  map[*ast.FieldExpr]uint64
}

type Checker struct {
	out            *CheckedFile
	scopes         []map[string]varEntry
	curFunc        *FuncInfo
	curMod         string // non-empty while checking an imported module body
	builtins       map[string]*Type
	entryCount     int
	syscallCount   int
	apEntryCount   int
	genericStructs map[string]*ast.StructDecl
	genericClasses map[string]*ast.ClassDecl
	genericFuncs   map[string]*ast.FuncDecl
}

type varEntry struct {
	typ     *Type
	mutable bool
}

// Check performs semantic analysis and type checking on a parsed AST File.
func Check(file *ast.File) (*CheckedFile, error) {
	out := &CheckedFile{
		File:        file,
		Types:       make(map[string]*Type),
		Funcs:       make(map[string]*FuncInfo),
		Modules:     make(map[string]map[string]*FuncInfo),
		ExprTypes:   make(map[ast.Expr]*Type),
		VarTypes:    make(map[*ast.VarStmt]*Type),
		MethodCalls: make(map[*ast.CallExpr]*FuncInfo),
		ModuleCalls: make(map[*ast.CallExpr]*FuncInfo),
		EnumConsts:  make(map[*ast.FieldExpr]uint64),
	}
	c := &Checker{
		out:            out,
			genericStructs: make(map[string]*ast.StructDecl),
			genericClasses: make(map[string]*ast.ClassDecl),
			genericFuncs:   make(map[string]*ast.FuncDecl),
			builtins: map[string]*Type{
				"void":   VoidType,
				"bool":   BoolType,
				"i32":    I32Type,
				"i64":    I64Type,
				"u8":     U8Type,
				"u16":    U16Type,
				"u32":    U32Type,
				"u64":    U64Type,
				"usize":  UsizeType,
				"string": StringType,
			},
		}

	// Pass 0: register imported struct/class names so imported function signatures can reference them.
	for _, dep := range file.Deps {
		for _, decl := range dep.Decls {
			switch d := decl.(type) {
			case *ast.StructDecl:
				if len(d.TypeParams) > 0 {
					continue
				}
				if _, exists := c.out.Types[d.Name]; !exists {
					_, packed := ast.HasAttr(d.Attrs, "packed")
					c.out.Types[d.Name] = &Type{Kind: KindStruct, Name: d.Name, Packed: packed}
				}
			case *ast.ClassDecl:
				if len(d.TypeParams) > 0 {
					continue
				}
				if _, exists := c.out.Types[d.Name]; !exists {
					t := &Type{Kind: KindClass, Name: d.Name}
					c.out.Types[d.Name] = t
					c.out.Classes = append(c.out.Classes, t)
				}
			}
		}
	}

	// Register imported module functions in their own namespaces first.
	for _, dep := range file.Deps {
		if _, ok := c.out.Modules[dep.Module]; !ok {
			c.out.Modules[dep.Module] = make(map[string]*FuncInfo)
		}
		modFuncs := c.out.Modules[dep.Module]
		for _, decl := range dep.Decls {
			fn, ok := decl.(*ast.FuncDecl)
			if !ok {
				continue
			}
			if _, exists := modFuncs[fn.Name]; exists {
				return nil, fmt.Errorf("%s: duplicate function %q in module %q", fn.Pos, fn.Name, dep.Module)
			}
			_, isNoGC := ast.HasAttr(fn.Attrs, "nogc")
			extAttr, isExtern := ast.HasAttr(fn.Attrs, "extern")
			if isExtern && fn.Body != nil {
				return nil, fmt.Errorf("%s: @extern function %q must not have a body", fn.Pos, fn.Name)
			}
			if !isExtern && fn.Body == nil {
				return nil, fmt.Errorf("%s: function %q requires a body (or @extern)", fn.Pos, fn.Name)
			}
			sym := dep.Module + "_" + fn.Name
			if isExtern && extAttr.Arg != "" {
				sym = extAttr.Arg
			}
			params := make([]*Type, len(fn.Params))
			hasGCLocal := false
			for i, p := range fn.Params {
				pt, err := c.resolveType(p.Type)
				if err != nil {
					return nil, err
				}
				params[i] = pt
				if pt.IsGC() {
					hasGCLocal = true
				}
			}
			ret := VoidType
			if fn.Ret != nil {
				var err error
				ret, err = c.resolveType(fn.Ret)
				if err != nil {
					return nil, err
				}
			}
			info := &FuncInfo{
				Decl:       fn,
				Symbol:     sym,
				Params:     params,
				Ret:        ret,
				IsNoGC:     isNoGC,
				IsExtern:   isExtern,
				HasGCLocal: hasGCLocal,
			}
			modFuncs[fn.Name] = info
			c.out.FuncOrder = append(c.out.FuncOrder, info)
		}
	}

	// Pass 1: register local struct/class names (defer generic templates).
	for _, decl := range file.Decls {
		switch d := decl.(type) {
		case *ast.StructDecl:
			if len(d.TypeParams) > 0 {
				c.genericStructs[d.Name] = d
				continue
			}
			if _, exists := c.out.Types[d.Name]; exists {
				return nil, fmt.Errorf("%s: duplicate type %q", d.Pos, d.Name)
			}
			_, packed := ast.HasAttr(d.Attrs, "packed")
			c.out.Types[d.Name] = &Type{Kind: KindStruct, Name: d.Name, Packed: packed}
		case *ast.ClassDecl:
			if len(d.TypeParams) > 0 {
				c.genericClasses[d.Name] = d
				continue
			}
			if _, exists := c.out.Types[d.Name]; exists {
				return nil, fmt.Errorf("%s: duplicate type %q", d.Pos, d.Name)
			}
			t := &Type{Kind: KindClass, Name: d.Name}
			c.out.Types[d.Name] = t
			c.out.Classes = append(c.out.Classes, t)
		case *ast.EnumDecl:
			if _, exists := c.out.Types[d.Name]; exists {
				return nil, fmt.Errorf("%s: duplicate type %q", d.Pos, d.Name)
			}
			vals := make(map[string]uint64, len(d.Variants))
			var next uint64
			for _, v := range d.Variants {
				if _, dup := vals[v.Name]; dup {
					return nil, fmt.Errorf("%s: duplicate enum variant %s.%s", v.Pos, d.Name, v.Name)
				}
				if v.HasValue {
					next = v.Value
				}
				vals[v.Name] = next
				next++
			}
			base := I32Type
			if d.BaseType != nil {
				var err error
				base, err = c.resolveType(d.BaseType)
				if err != nil {
					return nil, err
				}
				if !base.IsInteger() {
					return nil, fmt.Errorf("%s: enum backing type must be an integer, got %s", d.BaseType.Pos, base)
				}
			}
			c.out.Types[d.Name] = &Type{
				Kind:       KindEnum,
				Name:       d.Name,
				Size:       base.Size,
				Align:      base.Align,
				Signed:     base.Signed,
				EnumValues: vals,
			}
		}
	}

	// Pass 2: resolve imported and local concrete struct/class fields and compute layouts.
	for _, dep := range file.Deps {
		for _, decl := range dep.Decls {
			switch d := decl.(type) {
			case *ast.StructDecl:
				if len(d.TypeParams) > 0 {
					continue
				}
				t := c.out.Types[d.Name]
				if len(t.Fields) == 0 && len(d.Fields) > 0 {
					if err := c.layoutType(t, d.Fields); err != nil {
						return nil, err
					}
				}
			case *ast.ClassDecl:
				if len(d.TypeParams) > 0 {
					continue
				}
				t := c.out.Types[d.Name]
				if len(t.Fields) == 0 && len(d.Fields) > 0 {
					if err := c.layoutType(t, d.Fields); err != nil {
						return nil, err
					}
				}
			}
		}
	}
	for _, decl := range file.Decls {
		switch d := decl.(type) {
		case *ast.StructDecl:
			if len(d.TypeParams) > 0 {
				continue
			}
			if err := c.layoutType(c.out.Types[d.Name], d.Fields); err != nil {
				return nil, err
			}
		case *ast.ClassDecl:
			if len(d.TypeParams) > 0 {
				continue
			}
			if err := c.layoutType(c.out.Types[d.Name], d.Fields); err != nil {
				return nil, err
			}
		}
	}

	// Pass 3: register function and method signatures.
	registerFunc := func(fn *ast.FuncDecl, owner *Type) error {
		key := fn.Name
		if owner != nil {
			key = owner.Name + "_" + fn.Name
		}
		if _, exists := c.out.Funcs[key]; exists {
			return fmt.Errorf("%s: duplicate function %q", fn.Pos, key)
		}
		_, isNoGC := ast.HasAttr(fn.Attrs, "nogc")
		_, isEntry := ast.HasAttr(fn.Attrs, "entry")
		_, isSyscall := ast.HasAttr(fn.Attrs, "syscall")
		_, isApEntry := ast.HasAttr(fn.Attrs, "ap_entry")
		extAttr, isExtern := ast.HasAttr(fn.Attrs, "extern")
		if isEntry {
			if owner != nil {
				return fmt.Errorf("%s: method %q cannot be @entry", fn.Pos, key)
			}
			c.entryCount++
			if c.entryCount > 1 {
				return fmt.Errorf("%s: multiple @entry functions declared", fn.Pos)
			}
		}
		if isSyscall {
			if owner != nil {
				return fmt.Errorf("%s: method %q cannot be @syscall", fn.Pos, key)
			}
			if isEntry {
				return fmt.Errorf("%s: function %q cannot be both @entry and @syscall", fn.Pos, key)
			}
			if !isNoGC {
				return fmt.Errorf("%s: @syscall function %q must be annotated with @nogc", fn.Pos, key)
			}
			c.syscallCount++
			if c.syscallCount > 1 {
				return fmt.Errorf("%s: multiple @syscall functions declared", fn.Pos)
			}
		}
		if isApEntry {
			if owner != nil {
				return fmt.Errorf("%s: method %q cannot be @ap_entry", fn.Pos, key)
			}
			if isEntry || isSyscall {
				return fmt.Errorf("%s: function %q cannot combine @ap_entry with @entry or @syscall", fn.Pos, key)
			}
			if !isNoGC {
				return fmt.Errorf("%s: @ap_entry function %q must be annotated with @nogc", fn.Pos, key)
			}
			c.apEntryCount++
			if c.apEntryCount > 1 {
				return fmt.Errorf("%s: multiple @ap_entry functions declared", fn.Pos)
			}
		}
		if isExtern && fn.Body != nil {
			return fmt.Errorf("%s: @extern function %q must not have a body", fn.Pos, key)
		}
		if !isExtern && fn.Body == nil {
			return fmt.Errorf("%s: function %q requires a body (or @extern)", fn.Pos, key)
		}

		sym := key
		if isExtern && extAttr.Arg != "" {
			sym = extAttr.Arg
		}
		if isEntry {
			sym = "kmain"
		}
		if isSyscall {
			sym = "orbis_user_syscall_handler"
		}
		if isApEntry {
			sym = "orbis_user_ap_entry"
		}

		params := make([]*Type, len(fn.Params))
		hasGCLocal := false
		for i, p := range fn.Params {
			var pt *Type
			var err error
			if p.Type == nil {
				if owner == nil {
					return fmt.Errorf("%s: parameter %q requires a type", p.Pos, p.Name)
				}
				if owner.Kind == KindClass {
					pt = owner
				} else {
					pt = &Type{Kind: KindPtr, Name: "*" + owner.Name, Size: 8, Align: 8, Elem: owner}
				}
			} else {
				pt, err = c.resolveType(p.Type)
				if err != nil {
					return err
				}
			}
			params[i] = pt
			if pt.IsGC() {
				hasGCLocal = true
			}
		}
		ret := VoidType
		if fn.Ret != nil {
			var err error
			ret, err = c.resolveType(fn.Ret)
			if err != nil {
				return err
			}
		}

		if isSyscall {
			if len(params) != 6 {
				return fmt.Errorf("%s: @syscall function %q must take 6 u64 parameters (num, a1, a2, a3, a4, a5)", fn.Pos, key)
			}
			for i, pt := range params {
				if pt != U64Type {
					return fmt.Errorf("%s: @syscall function %q parameter %d must be u64, got %s", fn.Pos, key, i+1, pt.Name)
				}
			}
			if ret != U64Type {
				return fmt.Errorf("%s: @syscall function %q must return u64, got %s", fn.Pos, key, ret.Name)
			}
		}

		if isApEntry {
			if len(params) != 1 || params[0] != U64Type {
				return fmt.Errorf("%s: @ap_entry function %q must take a single u64 parameter (cpu_id)", fn.Pos, key)
			}
			if ret != VoidType {
				return fmt.Errorf("%s: @ap_entry function %q must return void, got %s", fn.Pos, key, ret.Name)
			}
		}

		info := &FuncInfo{
			Decl:       fn,
			Symbol:     sym,
			Params:     params,
			Ret:        ret,
			IsNoGC:     isNoGC,
			IsEntry:    isEntry,
			IsSyscall:  isSyscall,
			IsApEntry:  isApEntry,
			IsExtern:   isExtern,
			HasGCLocal: hasGCLocal,
		}
		c.out.Funcs[key] = info
		c.out.FuncOrder = append(c.out.FuncOrder, info)
		if owner != nil {
			if owner.Methods == nil {
				owner.Methods = make(map[string]*FuncInfo)
			}
			owner.Methods[fn.Name] = info
		}
		return nil
	}

	depMethodMods := make(map[*FuncInfo]string)
	for _, dep := range file.Deps {
		for _, decl := range dep.Decls {
			switch d := decl.(type) {
			case *ast.StructDecl:
				if len(d.TypeParams) > 0 {
					continue
				}
				owner := c.out.Types[d.Name]
				for _, m := range d.Methods {
					key := owner.Name + "_" + m.Name
					if _, exists := c.out.Funcs[key]; exists {
						continue
					}
					if err := registerFunc(m, owner); err != nil {
						return nil, err
					}
					depMethodMods[c.out.Funcs[key]] = dep.Module
				}
			case *ast.ClassDecl:
				if len(d.TypeParams) > 0 {
					continue
				}
				owner := c.out.Types[d.Name]
				for _, m := range d.Methods {
					key := owner.Name + "_" + m.Name
					if _, exists := c.out.Funcs[key]; exists {
						continue
					}
					if err := registerFunc(m, owner); err != nil {
						return nil, err
					}
					depMethodMods[c.out.Funcs[key]] = dep.Module
				}
			}
		}
	}

	for _, decl := range file.Decls {
		switch d := decl.(type) {
		case *ast.FuncDecl:
			if len(d.TypeParams) > 0 {
				c.genericFuncs[d.Name] = d
				continue
			}
			if err := registerFunc(d, nil); err != nil {
				return nil, err
			}
		case *ast.StructDecl:
			if len(d.TypeParams) > 0 {
				continue
			}
			owner := c.out.Types[d.Name]
			for _, m := range d.Methods {
				if err := registerFunc(m, owner); err != nil {
					return nil, err
				}
			}
		case *ast.ClassDecl:
			if len(d.TypeParams) > 0 {
				continue
			}
			owner := c.out.Types[d.Name]
			for _, m := range d.Methods {
				if err := registerFunc(m, owner); err != nil {
					return nil, err
				}
			}
		}
	}

	// Pass 4: type-check imported module function bodies.
	for _, dep := range file.Deps {
		c.curMod = dep.Module
		for _, decl := range dep.Decls {
			fn, ok := decl.(*ast.FuncDecl)
			if !ok {
				continue
			}
			info := c.out.Modules[dep.Module][fn.Name]
			if info.IsExtern {
				continue
			}
			c.curFunc = info
			c.pushScope()
			for i, p := range info.Decl.Params {
				c.defineVar(p.Name, info.Params[i], false)
			}
			if err := c.checkBlock(info.Decl.Body); err != nil {
				return nil, err
			}
			c.popScope()
		}
	}
	c.curMod = ""

	// Pass 5: type-check root function bodies (and imported struct/class methods).
	for _, info := range c.out.Funcs {
		if info.IsExtern {
			continue
		}
		c.curMod = depMethodMods[info]
		c.curFunc = info
		c.pushScope()
		for i, p := range info.Decl.Params {
			c.defineVar(p.Name, info.Params[i], false)
		}
		if err := c.checkBlock(info.Decl.Body); err != nil {
			return nil, err
		}
		c.popScope()
	}
	c.curMod = ""

	return out, nil
}

func alignUp(n, align int) int {
	if align <= 1 {
		return n
	}
	rem := n % align
	if rem == 0 {
		return n
	}
	return n + (align - rem)
}

func (c *Checker) layoutType(t *Type, fields []ast.Field) error {
	offset := 0
	maxAlign := 1
	for _, f := range fields {
		ft, err := c.resolveType(f.Type)
		if err != nil {
			return err
		}
		if ft.Kind == KindVoid {
			return fmt.Errorf("%s: field %q cannot have type void", f.Pos, f.Name)
		}
		fieldSize := ft.Size
		fieldAlign := ft.Align
		// Class references stored as fields are 8-byte pointers.
		if ft.Kind == KindClass {
			fieldSize = 8
			fieldAlign = 8
		}
		if t.Packed {
			fieldAlign = 1
		}
		offset = alignUp(offset, fieldAlign)
		t.Fields = append(t.Fields, FieldInfo{Name: f.Name, Type: ft, Offset: offset})
		offset += fieldSize
		if fieldAlign > maxAlign {
			maxAlign = fieldAlign
		}
	}
	t.Size = alignUp(offset, maxAlign)
	t.Align = maxAlign
	return nil
}

func (c *Checker) resolveType(ref *ast.TypeRef) (*Type, error) {
	if ref == nil {
		return VoidType, nil
	}
	if ref.IsFunc {
		params := make([]*Type, len(ref.ParamTypes))
		for i, pt := range ref.ParamTypes {
			rt, err := c.resolveType(pt)
			if err != nil {
				return nil, err
			}
			params[i] = rt
		}
		ret := VoidType
		if ref.RetType != nil {
			var err error
			ret, err = c.resolveType(ref.RetType)
			if err != nil {
				return nil, err
			}
		}
		return &Type{
			Kind:       KindFunc,
			Name:       ref.String(),
			Size:       8,
			Align:      8,
			FuncParams: params,
			FuncRet:    ret,
		}, nil
	}
	if ref.IsSlice {
		elem, err := c.resolveType(ref.Elem)
		if err != nil {
			return nil, err
		}
		return &Type{
			Kind:  KindArray,
			Name:  ref.String(),
			Size:  8,
			Align: 8,
			Elem:  elem,
		}, nil
	}
	if ref.IsPtr {
		elem, err := c.resolveType(ref.Elem)
		if err != nil {
			return nil, err
		}
		return &Type{
			Kind:     KindPtr,
			Name:     ref.String(),
			Size:     8,
			Align:    8,
			Volatile: ref.Volatile,
			Elem:     elem,
		}, nil
	}
	if t, ok := c.builtins[ref.Name]; ok {
		if len(ref.TypeArgs) > 0 {
			return nil, fmt.Errorf("%s: builtin type %q does not accept type arguments", ref.Pos, ref.Name)
		}
		return t, nil
	}
	if len(ref.TypeArgs) > 0 {
		return c.instantiateType(ref.Name, ref.TypeArgs, ref.Pos)
	}
	if t, ok := c.out.Types[ref.Name]; ok {
		return t, nil
	}
	return nil, fmt.Errorf("%s: unknown type %q", ref.Pos, ref.Name)
}

func (c *Checker) instantiateType(name string, argRefs []*ast.TypeRef, pos lexer.Pos) (*Type, error) {
	args := make([]*Type, len(argRefs))
	for i, ar := range argRefs {
		at, err := c.resolveType(ar)
		if err != nil {
			return nil, err
		}
		args[i] = at
	}
	mangled := mangleGeneric(name, args)
	if existing, ok := c.out.Types[mangled]; ok {
		return existing, nil
	}

	if name == "List" {
		if len(args) != 1 {
			return nil, fmt.Errorf("%s: List expects 1 type arg, got %d", pos, len(args))
		}
		t := &Type{
			Kind:  KindList,
			Name:  mangled,
			Size:  8,
			Align: 8,
			Elem:  args[0],
		}
		c.out.Types[mangled] = t
		return t, nil
	}

	if name == "Result" {
		if len(args) != 2 {
			return nil, fmt.Errorf("%s: Result expects 2 type args, got %d", pos, len(args))
		}
		okT, errT := args[0], args[1]
		okOff := alignUp(8, max(okT.Align, 1))
		okSize := okT.Size
		if okT.Kind == KindClass || okT.Kind == KindResult {
			okOff = 8
			okSize = 8
		}
		errAlign := max(errT.Align, 1)
		errSize := errT.Size
		if errT.Kind == KindClass || errT.Kind == KindResult {
			errAlign = 8
			errSize = 8
		}
		errOff := alignUp(okOff+okSize, errAlign)
		totalSize := alignUp(errOff+errSize, 8)
		t := &Type{
			Kind:    KindResult,
			Name:    mangled,
			Size:    totalSize,
			Align:   8,
			OkType:  okT,
			ErrType: errT,
			Fields: []FieldInfo{
				{Name: "tag", Type: U8Type, Offset: 0},
				{Name: "ok", Type: okT, Offset: okOff},
				{Name: "err", Type: errT, Offset: errOff},
			},
		}
		c.out.Types[mangled] = t
		c.out.Classes = append(c.out.Classes, t)
		return t, nil
	}

	if gd, ok := c.genericClasses[name]; ok {
		if len(gd.TypeParams) != len(args) {
			return nil, fmt.Errorf("%s: class %q expects %d type args, got %d", pos, name, len(gd.TypeParams), len(args))
		}
		subst := make(map[string]*ast.TypeRef, len(args))
		for i, tp := range gd.TypeParams {
			subst[tp] = typeToRef(args[i])
		}
		t := &Type{Kind: KindClass, Name: mangled}
		c.out.Types[mangled] = t
		c.out.Classes = append(c.out.Classes, t)
		fields := make([]ast.Field, len(gd.Fields))
		for i, f := range gd.Fields {
			fields[i] = ast.Field{Name: f.Name, Type: substTypeRef(f.Type, subst), Pos: f.Pos}
		}
		if err := c.layoutType(t, fields); err != nil {
			return nil, err
		}
		return t, nil
	}
	if gd, ok := c.genericStructs[name]; ok {
		if len(gd.TypeParams) != len(args) {
			return nil, fmt.Errorf("%s: struct %q expects %d type args, got %d", pos, name, len(gd.TypeParams), len(args))
		}
		subst := make(map[string]*ast.TypeRef, len(args))
		for i, tp := range gd.TypeParams {
			subst[tp] = typeToRef(args[i])
		}
		_, packed := ast.HasAttr(gd.Attrs, "packed")
		t := &Type{Kind: KindStruct, Name: mangled, Packed: packed}
		c.out.Types[mangled] = t
		fields := make([]ast.Field, len(gd.Fields))
		for i, f := range gd.Fields {
			fields[i] = ast.Field{Name: f.Name, Type: substTypeRef(f.Type, subst), Pos: f.Pos}
		}
		if err := c.layoutType(t, fields); err != nil {
			return nil, err
		}
		return t, nil
	}
	return nil, fmt.Errorf("%s: unknown generic type %q", pos, name)
}

func (c *Checker) instantiateFunc(name string, argRefs []*ast.TypeRef, pos lexer.Pos) (*FuncInfo, error) {
	gd, ok := c.genericFuncs[name]
	if !ok {
		return nil, fmt.Errorf("%s: undefined generic function %q", pos, name)
	}
	if len(gd.TypeParams) != len(argRefs) {
		return nil, fmt.Errorf("%s: function %q expects %d type args, got %d", pos, name, len(gd.TypeParams), len(argRefs))
	}
	args := make([]*Type, len(argRefs))
	for i, ar := range argRefs {
		at, err := c.resolveType(ar)
		if err != nil {
			return nil, err
		}
		args[i] = at
	}
	mangled := mangleGeneric(name, args)
	if existing, ok := c.out.Funcs[mangled]; ok {
		return existing, nil
	}
	subst := make(map[string]*ast.TypeRef, len(args))
	for i, tp := range gd.TypeParams {
		subst[tp] = typeToRef(args[i])
	}
	spec := cloneFuncWithSubst(gd, mangled, subst)
	_, isNoGC := ast.HasAttr(spec.Attrs, "nogc")
	params := make([]*Type, len(spec.Params))
	hasGCLocal := false
	for i, p := range spec.Params {
		pt, err := c.resolveType(p.Type)
		if err != nil {
			return nil, err
		}
		params[i] = pt
		if pt.IsGC() {
			hasGCLocal = true
		}
	}
	ret := VoidType
	if spec.Ret != nil {
		var err error
		ret, err = c.resolveType(spec.Ret)
		if err != nil {
			return nil, err
		}
	}
	info := &FuncInfo{
		Decl:       spec,
		Symbol:     mangled,
		Params:     params,
		Ret:        ret,
		IsNoGC:     isNoGC,
		HasGCLocal: hasGCLocal,
	}
	c.out.Funcs[mangled] = info
	c.out.FuncOrder = append(c.out.FuncOrder, info)

	// Type-check specialized body while preserving current checker state.
	prevFunc := c.curFunc
	prevScopes := c.scopes
	c.curFunc = info
	c.scopes = nil
	c.pushScope()
	for i, p := range spec.Params {
		c.defineVar(p.Name, params[i], false)
	}
	err := c.checkBlock(spec.Body)
	c.popScope()
	c.curFunc = prevFunc
	c.scopes = prevScopes
	if err != nil {
		return nil, err
	}
	return info, nil
}

func (c *Checker) pushScope() {
	c.scopes = append(c.scopes, make(map[string]varEntry))
}

func (c *Checker) popScope() {
	c.scopes = c.scopes[:len(c.scopes)-1]
}

func (c *Checker) defineVar(name string, typ *Type, mutable bool) {
	c.scopes[len(c.scopes)-1][name] = varEntry{typ: typ, mutable: mutable}
}

func (c *Checker) lookupVar(name string) (varEntry, bool) {
	for i := len(c.scopes) - 1; i >= 0; i-- {
		if v, ok := c.scopes[i][name]; ok {
			return v, true
		}
	}
	return varEntry{}, false
}

func (c *Checker) checkBlock(blk *ast.Block) error {
	c.pushScope()
	defer c.popScope()
	for _, st := range blk.Stmts {
		if err := c.checkStmt(st); err != nil {
			return err
		}
	}
	return nil
}

func (c *Checker) checkStmt(st ast.Stmt) error {
	switch s := st.(type) {
	case *ast.VarStmt:
		if s.Init == nil {
			if s.Type == nil {
				return fmt.Errorf("%s: variable %q requires a type or initializer", s.Pos, s.Name)
			}
			varTyp, err := c.resolveType(s.Type)
			if err != nil {
				return err
			}
			if varTyp.Kind == KindVoid {
				return fmt.Errorf("%s: variable %q cannot have type void", s.Pos, s.Name)
			}
			if varTyp.IsGC() {
				c.curFunc.HasGCLocal = true
			}
			c.out.VarTypes[s] = varTyp
			c.defineVar(s.Name, varTyp, s.Mutable)
			return nil
		}
		initType, err := c.checkExpr(s.Init)
		if err != nil {
			return err
		}
		varTyp := initType
		if s.Type != nil {
			varTyp, err = c.resolveType(s.Type)
			if err != nil {
				return err
			}
			if !c.isAssignable(varTyp, initType, s.Init) {
				return fmt.Errorf("%s: cannot assign %s to %s", s.Pos, initType, varTyp)
			}
		} else if initType.Kind == KindVoid {
			return fmt.Errorf("%s: cannot initialize variable %q with void", s.Pos, s.Name)
		}
		if varTyp.IsGC() {
			c.curFunc.HasGCLocal = true
		}
		c.out.VarTypes[s] = varTyp
		c.defineVar(s.Name, varTyp, s.Mutable)
		return nil

	case *ast.AssignStmt:
		lhsType, err := c.checkExpr(s.Target)
		if err != nil {
			return err
		}
		rhsType, err := c.checkExpr(s.Value)
		if err != nil {
			return err
		}
		if id, ok := s.Target.(*ast.Ident); ok {
			v, exists := c.lookupVar(id.Name)
			if !exists {
				return fmt.Errorf("%s: undefined variable %q", id.Pos, id.Name)
			}
			if !v.mutable {
				return fmt.Errorf("%s: cannot assign to immutable variable %q", s.Pos, id.Name)
			}
		}
		if !c.isAssignable(lhsType, rhsType, s.Value) {
			return fmt.Errorf("%s: cannot assign %s to %s", s.Pos, rhsType, lhsType)
		}
		return nil

	case *ast.ReturnStmt:
		if s.Value == nil {
			if c.curFunc.Ret.Kind != KindVoid {
				return fmt.Errorf("%s: expected return value of type %s", s.Pos, c.curFunc.Ret)
			}
			return nil
		}
		if re, ok := s.Value.(*ast.ResultExpr); ok && c.curFunc.Ret.Kind == KindResult {
			vt, err := c.checkExpr(re.Value)
			if err != nil {
				return err
			}
			want := c.curFunc.Ret.ErrType
			if re.IsOk {
				want = c.curFunc.Ret.OkType
			}
			if !c.isAssignable(want, vt, re.Value) {
				return fmt.Errorf("%s: cannot construct Result with %s, expected %s", re.Pos, vt, want)
			}
			c.out.ExprTypes[re] = c.curFunc.Ret
			return nil
		}
		vt, err := c.checkExpr(s.Value)
		if err != nil {
			return err
		}
		if !c.isAssignable(c.curFunc.Ret, vt, s.Value) {
			return fmt.Errorf("%s: cannot return %s from function returning %s", s.Pos, vt, c.curFunc.Ret)
		}
		return nil

	case *ast.IfStmt:
		ct, err := c.checkExpr(s.Cond)
		if err != nil {
			return err
		}
		if ct.Kind != KindBool {
			return fmt.Errorf("%s: if condition must be bool, got %s", s.Pos, ct)
		}
		if err := c.checkBlock(s.Then); err != nil {
			return err
		}
		if s.Else != nil {
			return c.checkBlock(s.Else)
		}
		return nil

	case *ast.WhileStmt:
		ct, err := c.checkExpr(s.Cond)
		if err != nil {
			return err
		}
		if ct.Kind != KindBool {
			return fmt.Errorf("%s: while condition must be bool, got %s", s.Pos, ct)
		}
		return c.checkBlock(s.Body)

	case *ast.ForRangeStmt:
		st, err := c.checkExpr(s.Start)
		if err != nil {
			return err
		}
		if !st.IsInteger() {
			return fmt.Errorf("%s: for range start must be integer, got %s", s.Pos, st)
		}
		et, err := c.checkExpr(s.End)
		if err != nil {
			return err
		}
		if !et.IsInteger() {
			return fmt.Errorf("%s: for range end must be integer, got %s", s.Pos, et)
		}
		c.pushScope()
		c.defineVar(s.Var, st, false)
		err = c.checkBlock(s.Body)
		c.popScope()
		return err

	case *ast.ForEachStmt:
		it, err := c.checkExpr(s.Iterable)
		if err != nil {
			return err
		}
		if it.Kind != KindArray && it.Kind != KindList {
			return fmt.Errorf("%s: cannot iterate over non-collection type %s", s.Pos, it)
		}
		if it.Elem.IsGC() {
			c.curFunc.HasGCLocal = true
		}
		c.pushScope()
		c.defineVar(s.Var, it.Elem, false)
		err = c.checkBlock(s.Body)
		c.popScope()
		return err

	case *ast.MatchStmt:
		st, err := c.checkExpr(s.Subject)
		if err != nil {
			return err
		}
		for _, arm := range s.Arms {
			if arm.IsResultArm {
				if st.Kind != KindResult {
					return fmt.Errorf("%s: Ok/Err pattern requires Result<T, E> subject, got %s", arm.Pos, st)
				}
				bindType := st.ErrType
				if arm.IsResultOk {
					bindType = st.OkType
				}
				if bindType.IsGC() {
					c.curFunc.HasGCLocal = true
				}
				c.pushScope()
				c.defineVar(arm.ResultBind, bindType, false)
				err = c.checkBlock(arm.Body)
				c.popScope()
				if err != nil {
					return err
				}
				continue
			}
			if !arm.IsWildcard {
				pt, err := c.checkExpr(arm.Pattern)
				if err != nil {
					return err
				}
				if !st.Equal(pt) && !(st.IsInteger() && pt.IsInteger()) {
					return fmt.Errorf("%s: match pattern type %s does not match subject type %s", arm.Pos, pt, st)
				}
			}
			if err := c.checkBlock(arm.Body); err != nil {
				return err
			}
		}
		return nil

	case *ast.ExprStmt:
		_, err := c.checkExpr(s.Expr)
		return err

	case *ast.DeferStmt:
		_, err := c.checkExpr(s.Expr)
		return err

	default:
		return fmt.Errorf("unsupported statement %T", st)
	}
}

func (c *Checker) isAssignable(dst, src *Type, srcExpr ast.Expr) bool {
	if dst.Equal(src) {
		return true
	}
	// Allow integer literal coercion into any integer type for ergonomics.
	if dst.IsInteger() {
		if _, ok := srcExpr.(*ast.IntLit); ok {
			return true
		}
	}
	// Allow null into any pointer-like type.
	if dst.IsPointerLike() {
		if _, ok := srcExpr.(*ast.NullLit); ok {
			return true
		}
	}
	return false
}

func (c *Checker) checkExpr(expr ast.Expr) (*Type, error) {
	t, err := c.checkExprInner(expr)
	if err != nil {
		return nil, err
	}
	c.out.ExprTypes[expr] = t
	return t, nil
}

func (c *Checker) checkExprInner(expr ast.Expr) (*Type, error) {
	switch e := expr.(type) {
	case *ast.IntLit:
		return I32Type, nil
	case *ast.StringLit:
		return StringType, nil
	case *ast.InterpExpr:
		if c.curFunc.IsNoGC {
			return nil, fmt.Errorf("%s: cannot use string interpolation inside @nogc function %q", e.Pos, c.curFunc.Decl.Name)
		}
		for _, part := range e.Parts {
			pt, err := c.checkExpr(part)
			if err != nil {
				return nil, err
			}
			if pt.Kind != KindString && !pt.IsInteger() && pt.Kind != KindBool {
				return nil, fmt.Errorf("%s: cannot interpolate type %s into string", part.GetPos(), pt)
			}
		}
		return StringType, nil
	case *ast.BoolLit:
		return BoolType, nil
	case *ast.NullLit:
		return &Type{Kind: KindPtr, Name: "*void", Size: 8, Align: 8, Elem: VoidType}, nil
	case *ast.Ident:
		if v, ok := c.lookupVar(e.Name); ok {
			return v.typ, nil
		}
		if c.curMod != "" {
			if modFuncs, mok := c.out.Modules[c.curMod]; mok {
				if fn, ok := modFuncs[e.Name]; ok {
					return &Type{
						Kind:       KindFunc,
						Size:       8,
						Align:      8,
						FuncParams: fn.Params,
						FuncRet:    fn.Ret,
					}, nil
				}
			}
		}
		if fn, ok := c.out.Funcs[e.Name]; ok {
			return &Type{
				Kind:       KindFunc,
				Size:       8,
				Align:      8,
				FuncParams: fn.Params,
				FuncRet:    fn.Ret,
			}, nil
		}
		return nil, fmt.Errorf("%s: undefined variable %q", e.Pos, e.Name)

	case *ast.ResultExpr:
		return nil, fmt.Errorf("%s: Ok/Err requires a Result<T, E> return context", e.Pos)

	case *ast.ArrayLit:
		if c.curFunc.IsNoGC {
			return nil, fmt.Errorf("%s: cannot allocate array literal inside @nogc function %q", e.Pos, c.curFunc.Decl.Name)
		}
		if len(e.Elems) == 0 {
			return nil, fmt.Errorf("%s: empty array literal is not yet supported", e.Pos)
		}
		elemType, err := c.checkExpr(e.Elems[0])
		if err != nil {
			return nil, err
		}
		for i := 1; i < len(e.Elems); i++ {
			et, err := c.checkExpr(e.Elems[i])
			if err != nil {
				return nil, err
			}
			if !c.isAssignable(elemType, et, e.Elems[i]) {
				return nil, fmt.Errorf("%s: array element %d has type %s, expected %s", e.Elems[i].GetPos(), i, et, elemType)
			}
		}
		return &Type{
			Kind:  KindArray,
			Name:  "[]" + elemType.String(),
			Size:  8,
			Align: 8,
			Elem:  elemType,
		}, nil

	case *ast.IndexExpr:
		objType, err := c.checkExpr(e.Object)
		if err != nil {
			return nil, err
		}
		if objType.Kind != KindArray {
			return nil, fmt.Errorf("%s: cannot index non-array type %s", e.Pos, objType)
		}
		idxType, err := c.checkExpr(e.Index)
		if err != nil {
			return nil, err
		}
		if !idxType.IsInteger() {
			return nil, fmt.Errorf("%s: array index must be integer, got %s", e.Index.GetPos(), idxType)
		}
		return objType.Elem, nil

	case *ast.SliceExpr:
		if c.curFunc.IsNoGC {
			return nil, fmt.Errorf("%s: cannot slice array inside @nogc function %q", e.Pos, c.curFunc.Decl.Name)
		}
		objType, err := c.checkExpr(e.Object)
		if err != nil {
			return nil, err
		}
		if objType.Kind != KindArray {
			return nil, fmt.Errorf("%s: cannot slice non-array type %s", e.Pos, objType)
		}
		st, err := c.checkExpr(e.Start)
		if err != nil {
			return nil, err
		}
		if !st.IsInteger() {
			return nil, fmt.Errorf("%s: slice start must be integer, got %s", e.Start.GetPos(), st)
		}
		et, err := c.checkExpr(e.End)
		if err != nil {
			return nil, err
		}
		if !et.IsInteger() {
			return nil, fmt.Errorf("%s: slice end must be integer, got %s", e.End.GetPos(), et)
		}
		return objType, nil

	case *ast.NewExpr:
		if c.curFunc.IsNoGC {
			return nil, fmt.Errorf("%s: cannot allocate class %q inside @nogc function %q", e.Pos, e.TypeName, c.curFunc.Decl.Name)
		}
		var t *Type
		var err error
		if len(e.TypeArgs) > 0 {
			t, err = c.instantiateType(e.TypeName, e.TypeArgs, e.Pos)
			if err != nil {
				return nil, err
			}
		} else {
			var ok bool
			t, ok = c.out.Types[e.TypeName]
			if !ok {
				return nil, fmt.Errorf("%s: %q is not a class type", e.Pos, e.TypeName)
			}
		}
		if t.Kind != KindClass && t.Kind != KindList {
			return nil, fmt.Errorf("%s: %q is not a class type", e.Pos, e.TypeName)
		}
		return t, nil

	case *ast.FieldExpr:
		if id, ok := e.Object.(*ast.Ident); ok {
			if _, isLocal := c.lookupVar(id.Name); !isLocal {
				if t, isType := c.out.Types[id.Name]; isType && t.Kind == KindEnum {
					val, exists := t.EnumValues[e.Field]
					if !exists {
						return nil, fmt.Errorf("%s: enum %s has no variant %q", e.Pos, t.Name, e.Field)
					}
					c.out.EnumConsts[e] = val
					return t, nil
				}
			}
		}
		objType, err := c.checkExpr(e.Object)
		if err != nil {
			return nil, err
		}
		base := objType
		if base.Kind == KindPtr && (base.Elem.Kind == KindStruct || base.Elem.Kind == KindClass) {
			base = base.Elem
		}
		if base.Kind != KindStruct && base.Kind != KindClass {
			return nil, fmt.Errorf("%s: cannot access field %q on type %s", e.Pos, e.Field, objType)
		}
		f, ok := base.FieldByName(e.Field)
		if !ok {
			return nil, fmt.Errorf("%s: type %s has no field %q", e.Pos, base, e.Field)
		}
		return f.Type, nil

	case *ast.CallExpr:
		switch callee := e.Callee.(type) {
		case *ast.Ident:
			if v, isVar := c.lookupVar(callee.Name); isVar && v.typ.Kind == KindFunc && len(e.TypeArgs) == 0 {
				if len(e.Args) != len(v.typ.FuncParams) {
					return nil, fmt.Errorf("%s: function pointer %q expects %d args, got %d", e.Pos, callee.Name, len(v.typ.FuncParams), len(e.Args))
				}
				for i, arg := range e.Args {
					at, err := c.checkExpr(arg)
					if err != nil {
						return nil, err
					}
					if !c.isAssignable(v.typ.FuncParams[i], at, arg) {
						return nil, fmt.Errorf("%s: argument %d of %q: expected %s, got %s", arg.GetPos(), i+1, callee.Name, v.typ.FuncParams[i], at)
					}
				}
				return v.typ.FuncRet, nil
			}
			var fn *FuncInfo
			var ok bool
			if len(e.TypeArgs) > 0 {
				var err error
				fn, err = c.instantiateFunc(callee.Name, e.TypeArgs, e.Pos)
				if err != nil {
					return nil, err
				}
				ok = true
			} else {
				if c.curMod != "" {
					if modFuncs, mok := c.out.Modules[c.curMod]; mok {
						fn, ok = modFuncs[callee.Name]
					}
				}
				if !ok {
					fn, ok = c.out.Funcs[callee.Name]
				}
			}
			if !ok {
				return nil, fmt.Errorf("%s: undefined function %q", callee.Pos, callee.Name)
			}
			if c.curFunc.IsNoGC && !fn.IsNoGC {
				return nil, fmt.Errorf("%s: @nogc function %q cannot call non-@nogc function %q", e.Pos, c.curFunc.Decl.Name, fn.Decl.Name)
			}
			if len(e.Args) != len(fn.Params) {
				return nil, fmt.Errorf("%s: function %q expects %d args, got %d", e.Pos, callee.Name, len(fn.Params), len(e.Args))
			}
			for i, arg := range e.Args {
				at, err := c.checkExpr(arg)
				if err != nil {
					return nil, err
				}
				if !c.isAssignable(fn.Params[i], at, arg) {
					return nil, fmt.Errorf("%s: argument %d of %q: expected %s, got %s", arg.GetPos(), i+1, callee.Name, fn.Params[i], at)
				}
			}
			if len(e.TypeArgs) > 0 || (c.curMod != "" && c.out.Modules[c.curMod][callee.Name] == fn) {
				c.out.ModuleCalls[e] = fn
			}
			return fn.Ret, nil

		case *ast.FieldExpr:
			// Check built-in methods on List<T>.
			if objType, err := c.checkExpr(callee.Object); err == nil && objType.Kind == KindList {
				switch callee.Field {
				case "len":
					if len(e.Args) != 0 {
						return nil, fmt.Errorf("%s: %s.len expects 0 args", e.Pos, objType.Name)
					}
					return U64Type, nil
				case "clear":
					if len(e.Args) != 0 {
						return nil, fmt.Errorf("%s: %s.clear expects 0 args", e.Pos, objType.Name)
					}
					return VoidType, nil
				case "pop":
					if len(e.Args) != 0 {
						return nil, fmt.Errorf("%s: %s.pop expects 0 args", e.Pos, objType.Name)
					}
					return objType.Elem, nil
				case "push":
					if c.curFunc.IsNoGC {
						return nil, fmt.Errorf("%s: cannot call List.push inside @nogc function %q", e.Pos, c.curFunc.Decl.Name)
					}
					if len(e.Args) != 1 {
						return nil, fmt.Errorf("%s: %s.push expects 1 arg", e.Pos, objType.Name)
					}
					at, err := c.checkExpr(e.Args[0])
					if err != nil {
						return nil, err
					}
					if !c.isAssignable(objType.Elem, at, e.Args[0]) {
						return nil, fmt.Errorf("%s: List.push expected %s, got %s", e.Args[0].GetPos(), objType.Elem, at)
					}
					return VoidType, nil
				case "get":
					if len(e.Args) != 1 {
						return nil, fmt.Errorf("%s: %s.get expects 1 arg", e.Pos, objType.Name)
					}
					it, err := c.checkExpr(e.Args[0])
					if err != nil {
						return nil, err
					}
					if !it.IsInteger() {
						return nil, fmt.Errorf("%s: List.get index must be integer, got %s", e.Args[0].GetPos(), it)
					}
					return objType.Elem, nil
				case "set":
					if len(e.Args) != 2 {
						return nil, fmt.Errorf("%s: %s.set expects 2 args", e.Pos, objType.Name)
					}
					it, err := c.checkExpr(e.Args[0])
					if err != nil {
						return nil, err
					}
					if !it.IsInteger() {
						return nil, fmt.Errorf("%s: List.set index must be integer, got %s", e.Args[0].GetPos(), it)
					}
					vt, err := c.checkExpr(e.Args[1])
					if err != nil {
						return nil, err
					}
					if !c.isAssignable(objType.Elem, vt, e.Args[1]) {
						return nil, fmt.Errorf("%s: List.set expected %s, got %s", e.Args[1].GetPos(), objType.Elem, vt)
					}
					return VoidType, nil
				default:
					return nil, fmt.Errorf("%s: List type has no method %q", callee.Pos, callee.Field)
				}
			}
			// Check built-in .len() method on []T arrays.
			if objType, err := c.checkExpr(callee.Object); err == nil && objType.Kind == KindArray && callee.Field == "len" {
				if len(e.Args) != 0 {
					return nil, fmt.Errorf("%s: %s.len expects 0 args", e.Pos, objType.Name)
				}
				return U64Type, nil
			}
			// Check built-in methods on Result<T, E>.
			if objType, err := c.checkExpr(callee.Object); err == nil && objType.Kind == KindResult {
				switch callee.Field {
				case "is_ok", "is_err":
					if len(e.Args) != 0 {
						return nil, fmt.Errorf("%s: %s.%s expects 0 args", e.Pos, objType.Name, callee.Field)
					}
					return BoolType, nil
				case "unwrap":
					if len(e.Args) != 0 {
						return nil, fmt.Errorf("%s: %s.unwrap expects 0 args", e.Pos, objType.Name)
					}
					return objType.OkType, nil
				case "unwrap_err":
					if len(e.Args) != 0 {
						return nil, fmt.Errorf("%s: %s.unwrap_err expects 0 args", e.Pos, objType.Name)
					}
					return objType.ErrType, nil
				default:
					return nil, fmt.Errorf("%s: Result type has no method %q", callee.Pos, callee.Field)
				}
			}

			// Check for module-qualified call: `mod.func(args...)`
			if modIdent, ok := callee.Object.(*ast.Ident); ok {
				if _, isLocal := c.lookupVar(modIdent.Name); !isLocal {
					if modFuncs, isMod := c.out.Modules[modIdent.Name]; isMod {
						fn, exists := modFuncs[callee.Field]
						if !exists {
							return nil, fmt.Errorf("%s: module %q has no function %q", callee.Pos, modIdent.Name, callee.Field)
						}
						if c.curFunc.IsNoGC && !fn.IsNoGC {
							return nil, fmt.Errorf("%s: @nogc function %q cannot call non-@nogc function %s.%s", e.Pos, c.curFunc.Decl.Name, modIdent.Name, callee.Field)
						}
						if len(e.Args) != len(fn.Params) {
							return nil, fmt.Errorf("%s: %s.%s expects %d args, got %d", e.Pos, modIdent.Name, callee.Field, len(fn.Params), len(e.Args))
						}
						for i, arg := range e.Args {
							at, err := c.checkExpr(arg)
							if err != nil {
								return nil, err
							}
							if !c.isAssignable(fn.Params[i], at, arg) {
								return nil, fmt.Errorf("%s: argument %d of %s.%s: expected %s, got %s", arg.GetPos(), i+1, modIdent.Name, callee.Field, fn.Params[i], at)
							}
						}
						c.out.ModuleCalls[e] = fn
						return fn.Ret, nil
					}
				}
			}

			objType, err := c.checkExpr(callee.Object)
			if err != nil {
				return nil, err
			}
			base := objType
			if base.Kind == KindPtr && (base.Elem.Kind == KindStruct || base.Elem.Kind == KindClass) {
				base = base.Elem
			}
			method, ok := base.Methods[callee.Field]
			if !ok {
				return nil, fmt.Errorf("%s: type %s has no method %q", callee.Pos, base, callee.Field)
			}
			if c.curFunc.IsNoGC && !method.IsNoGC {
				return nil, fmt.Errorf("%s: @nogc function %q cannot call non-@nogc method %s.%s", e.Pos, c.curFunc.Decl.Name, base.Name, callee.Field)
			}
			expectedArgs := len(method.Params) - 1
			if len(e.Args) != expectedArgs {
				return nil, fmt.Errorf("%s: method %s.%s expects %d args, got %d", e.Pos, base.Name, callee.Field, expectedArgs, len(e.Args))
			}
			for i, arg := range e.Args {
				at, err := c.checkExpr(arg)
				if err != nil {
					return nil, err
				}
				if !c.isAssignable(method.Params[i+1], at, arg) {
					return nil, fmt.Errorf("%s: argument %d of %s.%s: expected %s, got %s", arg.GetPos(), i+1, base.Name, callee.Field, method.Params[i+1], at)
				}
			}
			c.out.MethodCalls[e] = method
			return method.Ret, nil

		default:
			return nil, fmt.Errorf("%s: only direct function and method calls are supported", e.Pos)
		}

	case *ast.CastExpr:
		src, err := c.checkExpr(e.Expr)
		if err != nil {
			return nil, err
		}
		dst, err := c.resolveType(e.Type)
		if err != nil {
			return nil, err
		}
		if (src.IsInteger() || src.IsPointerLike() || src.Kind == KindEnum) &&
			(dst.IsInteger() || dst.IsPointerLike() || dst.Kind == KindEnum) {
			return dst, nil
		}
		return nil, fmt.Errorf("%s: invalid cast from %s to %s", e.Pos, src, dst)

	case *ast.UnaryExpr:
		et, err := c.checkExpr(e.Expr)
		if err != nil {
			return nil, err
		}
		switch e.Op {
		case lexer.Minus:
			if !et.IsInteger() {
				return nil, fmt.Errorf("%s: unary '-' requires integer, got %s", e.Pos, et)
			}
			return et, nil
		case lexer.Bang:
			if et.Kind != KindBool {
				return nil, fmt.Errorf("%s: unary '!' requires bool, got %s", e.Pos, et)
			}
			return BoolType, nil
		case lexer.Star:
			if et.Kind != KindPtr {
				return nil, fmt.Errorf("%s: cannot dereference non-pointer type %s", e.Pos, et)
			}
			return et.Elem, nil
		case lexer.Amp:
			return &Type{Kind: KindPtr, Name: "*" + et.String(), Size: 8, Align: 8, Elem: et}, nil
		default:
			return nil, fmt.Errorf("%s: unsupported unary operator %s", e.Pos, e.Op)
		}

	case *ast.BinaryExpr:
		lt, err := c.checkExpr(e.Left)
		if err != nil {
			return nil, err
		}
		rt, err := c.checkExpr(e.Right)
		if err != nil {
			return nil, err
		}
		switch e.Op {
		case lexer.Plus, lexer.Minus, lexer.Star, lexer.Slash, lexer.Percent,
			lexer.Amp, lexer.Pipe, lexer.Caret, lexer.LtLt, lexer.GtGt:
			if lt.IsInteger() && rt.IsInteger() {
				if lt.Size >= rt.Size {
					return lt, nil
				}
				return rt, nil
			}
			if e.Op == lexer.Plus && lt.Kind == KindString && rt.Kind == KindString {
				if c.curFunc.IsNoGC {
					return nil, fmt.Errorf("%s: cannot concatenate strings inside @nogc function %q", e.Pos, c.curFunc.Decl.Name)
				}
				return StringType, nil
			}
			if e.Op == lexer.Plus && lt.Kind == KindPtr && rt.IsInteger() {
				return lt, nil
			}
			return nil, fmt.Errorf("%s: invalid operands for %s: %s and %s", e.Pos, e.Op, lt, rt)
		case lexer.EqEq, lexer.BangEq:
			if lt.Equal(rt) || (lt.IsInteger() && rt.IsInteger()) || (lt.IsPointerLike() && rt.IsPointerLike()) {
				return BoolType, nil
			}
			return nil, fmt.Errorf("%s: cannot compare %s and %s", e.Pos, lt, rt)
		case lexer.Lt, lexer.LtEq, lexer.Gt, lexer.GtEq:
			if lt.IsInteger() && rt.IsInteger() {
				return BoolType, nil
			}
			return nil, fmt.Errorf("%s: cannot order %s and %s", e.Pos, lt, rt)
		case lexer.AmpAmp, lexer.PipePipe:
			if lt.Kind == KindBool && rt.Kind == KindBool {
				return BoolType, nil
			}
			return nil, fmt.Errorf("%s: logical operator %s requires bool operands", e.Pos, e.Op)
		default:
			return nil, fmt.Errorf("%s: unsupported binary operator %s", e.Pos, e.Op)
		}

	default:
		return nil, fmt.Errorf("unsupported expression %T", expr)
	}
}
