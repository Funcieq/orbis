package orbis_test

import (
	"strings"
	"testing"

	"github.com/Funcieq/orbis/internal/codegen/qbe"
	"github.com/Funcieq/orbis/internal/loader"
	"github.com/Funcieq/orbis/internal/parser"
	"github.com/Funcieq/orbis/internal/sema"
)

func compileIR(t *testing.T, src string) string {
	t.Helper()
	file, err := parser.Parse(src)
	if err != nil {
		t.Fatalf("parse failed: %v", err)
	}
	checked, err := sema.Check(file)
	if err != nil {
		t.Fatalf("sema failed: %v", err)
	}
	ir, err := qbe.Emit(checked)
	if err != nil {
		t.Fatalf("codegen failed: %v", err)
	}
	return ir
}

func TestNoGCRejectsAllocation(t *testing.T) {
	src := `
module test
class Box { value: i32 }

@nogc
fn bad(): void {
	let b = new Box()
}
`
	file, err := parser.Parse(src)
	if err != nil {
		t.Fatalf("parse failed: %v", err)
	}
	_, err = sema.Check(file)
	if err == nil {
		t.Fatal("expected @nogc error when allocating class, got nil")
	}
	if !strings.Contains(err.Error(), "@nogc") {
		t.Fatalf("expected error to mention @nogc, got: %v", err)
	}
}

func TestNoGCRejectsCallingManagedFn(t *testing.T) {
	src := `
module test
fn managed(): void {}

@nogc
fn low_level(): void {
	managed()
}
`
	file, err := parser.Parse(src)
	if err != nil {
		t.Fatalf("parse failed: %v", err)
	}
	_, err = sema.Check(file)
	if err == nil {
		t.Fatal("expected @nogc error when calling non-@nogc function, got nil")
	}
	if !strings.Contains(err.Error(), "@nogc") {
		t.Fatalf("expected error to mention @nogc, got: %v", err)
	}
}

func TestShadowStackAndTypeInfoEmitted(t *testing.T) {
	src := `
module test
class Node {
	value: i32
	next: Node
}

@entry
fn main(): void {
	let a = new Node()
	a.value = 42
	a.next = null
}
`
	ir := compileIR(t, src)
	checks := []string{
		"export function $kmain()",
		"%__gc_frame =l alloc8",
		"loadl $orbis_gc_top",
		"storel %__gc_frame, $orbis_gc_top",
		"call $orbis_gc_alloc(l 16, l $__typeinfo_Node)",
		"data $__gcoff_Node = { l 8 }",
		"data $__typeinfo_Node = { l $Node_name, l 16, l 1, l $__gcoff_Node }",
	}
	for _, want := range checks {
		if !strings.Contains(ir, want) {
			t.Errorf("generated QBE IR missing %q\nIR:\n%s", want, ir)
		}
	}
}

func TestNoGCFunctionHasNoShadowStack(t *testing.T) {
	src := `
module test
@nogc
fn add(a: i32, b: i32): i32 {
	return a + b
}
`
	ir := compileIR(t, src)
	if strings.Contains(ir, "__gc_frame") {
		t.Fatalf("expected no shadow stack frame in @nogc function\nIR:\n%s", ir)
	}
}

func TestMethodsAndBitwiseOps(t *testing.T) {
	src := `
module test
class Counter {
	value: u32
	fn inc(self, delta: u32): u32 {
		self.value = (self.value + delta) | (1 << 2)
		return self.value
	}
}

@entry
fn main(): void {
	let c = new Counter()
	let v = c.inc(3)
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"export function w $Counter_inc(l %arg_self, w %arg_delta)",
		"shl",
		"or ",
		"call $Counter_inc(",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("generated IR missing %q\nIR:\n%s", want, ir)
		}
	}
}

func TestDeferEmittedInLIFOOrder(t *testing.T) {
	src := `
module test
@nogc
@extern("first")
fn first(): void

@nogc
@extern("second")
fn second(): void

@nogc
fn run(): void {
	defer first()
	defer second()
}
`
	ir := compileIR(t, src)
	idxSecond := strings.Index(ir, "call $second()")
	idxFirst := strings.Index(ir, "call $first()")
	if idxSecond < 0 || idxFirst < 0 {
		t.Fatalf("expected both deferred calls in IR\nIR:\n%s", ir)
	}
	if idxSecond > idxFirst {
		t.Fatalf("expected deferred calls in LIFO order (second before first)\nIR:\n%s", ir)
	}
}

func TestNoGCRejectsManagedMethodCall(t *testing.T) {
	src := `
module test
class Foo {
	x: i32
	fn touch(self): void {}
}

@nogc
fn bad(f: Foo): void {
	f.touch()
}
`
	file, err := parser.Parse(src)
	if err != nil {
		t.Fatalf("parse failed: %v", err)
	}
	_, err = sema.Check(file)
	if err == nil {
		t.Fatal("expected @nogc error when calling non-@nogc method, got nil")
	}
	if !strings.Contains(err.Error(), "@nogc") {
		t.Fatalf("expected error to mention @nogc, got: %v", err)
	}
}

func TestStdlibImportLoader(t *testing.T) {
	file, err := loader.Load("../examples/hello/kernel.orb", []string{"../std"})
	if err != nil {
		t.Fatalf("loader failed: %v", err)
	}
	checked, err := sema.Check(file)
	if err != nil {
		t.Fatalf("sema failed: %v", err)
	}
	ir, err := qbe.Emit(checked)
	if err != nil {
		t.Fatalf("codegen failed: %v", err)
	}
	for _, want := range []string{
		"call $serial_writeln(",
		"call $orbis_console_clear(",
		"call $orbis_gc_collections()",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in IR from stdlib-imported kernel\nIR:\n%s", want, ir)
		}
	}
}

func TestStringEqualityCallsRuntime(t *testing.T) {
	src := `
module test
@nogc
fn is_help(s: string): bool {
	return s == "help"
}
`
	ir := compileIR(t, src)
	if !strings.Contains(ir, "call $orbis_str_eq(") {
		t.Fatalf("expected string equality to call $orbis_str_eq\nIR:\n%s", ir)
	}
}

func TestElseIfChain(t *testing.T) {
	src := `
module test
@nogc
fn classify(x: i32): i32 {
	if x < 0 {
		return -1
	} else if x == 0 {
		return 0
	} else {
		return 1
	}
}
`
	ir := compileIR(t, src)
	if !strings.Contains(ir, "ret -1") && !strings.Contains(ir, "sub 0, 1") {
		t.Fatalf("expected negated return in else-if IR\nIR:\n%s", ir)
	}
}

func TestForRangeAndCompoundAssign(t *testing.T) {
	src := `
module test
@nogc
fn sum(n: i32): i32 {
	var total: i32 = 0
	for i in 0..n {
		total += i
	}
	total -= 1
	return total
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"@for_cond.",
		"@for_body.",
		"@for_end.",
		"add ",
		"sub ",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in IR\nIR:\n%s", want, ir)
		}
	}
}

func TestStringConcatAndNoGCRejection(t *testing.T) {
	okSrc := `
module test
fn greet(name: string): string {
	return "Hello, " + name
}
`
	ir := compileIR(t, okSrc)
	if !strings.Contains(ir, "call $orbis_str_concat(") {
		t.Fatalf("expected string concat to call $orbis_str_concat\nIR:\n%s", ir)
	}

	badSrc := `
module test
@nogc
fn bad(name: string): string {
	return "Hello, " + name
}
`
	file, err := parser.Parse(badSrc)
	if err != nil {
		t.Fatalf("parse failed: %v", err)
	}
	_, err = sema.Check(file)
	if err == nil || !strings.Contains(err.Error(), "@nogc") {
		t.Fatalf("expected @nogc error on string concat, got: %v", err)
	}
}

func TestGenericFuncAndClassWithGCTypeInfo(t *testing.T) {
	src := `
module test
class Node {
	value: i32
}

class Box<T> {
	item: T
}

@nogc
fn identity<T>(x: T): T {
	return x
}

@entry
fn main(): void {
	let n = identity<i32>(42)
	let b = new Box<Node>()
	b.item = new Node()
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"export function w $identity__i32(w %arg_x)",
		"call $identity__i32(w 42)",
		"data $__gcoff_Box__Node = { l 0 }",
		"data $__typeinfo_Box__Node = { l $Box__Node_name, l 8, l 1, l $__gcoff_Box__Node }",
		"call $orbis_gc_alloc(l 8, l $__typeinfo_Box__Node)",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in generic IR\nIR:\n%s", want, ir)
		}
	}
}

func TestEnumDeclarationAndTypeSafety(t *testing.T) {
	okSrc := `
module test
enum Status {
	Ok,
	Err,
	Timeout = 10,
}

@nogc
fn is_timeout(s: Status): bool {
	return s == Status.Timeout
}
`
	ir := compileIR(t, okSrc)
	if !strings.Contains(ir, "ceqw") || !strings.Contains(ir, "10") {
		t.Fatalf("expected enum comparison with constant 10\nIR:\n%s", ir)
	}

	badSrc := `
module test
enum A { X }
enum B { Y }

@nogc
fn mix(): bool {
	return A.X == B.Y
}
`
	file, err := parser.Parse(badSrc)
	if err != nil {
		t.Fatalf("parse failed: %v", err)
	}
	if _, err := sema.Check(file); err == nil {
		t.Fatal("expected type error when comparing different enum types")
	}
}

func TestEnumBackingTypeU8(t *testing.T) {
	src := `
module test
enum Mode : u8 {
	Idle,
	Running = 2,
}

@nogc
fn test_mode(m: Mode): Mode {
	var cur: Mode = m
	cur = Mode.Running
	return cur
}
`
	ir := compileIR(t, src)
	if !strings.Contains(ir, "storeb") || !strings.Contains(ir, "loadub") {
		t.Fatalf("expected 1-byte storeb/loadub for enum : u8\nIR:\n%s", ir)
	}
}

func TestMatchOnEnumAndString(t *testing.T) {
	src := `
module test
enum State : u8 {
	Idle,
	Active,
}

@nogc
fn code(s: State): i32 {
	match s {
		State.Idle => { return 0 }
		State.Active => { return 1 }
		_ => { return 2 }
	}
}

@nogc
fn cmd_id(cmd: string): i32 {
	match cmd {
		"help" => { return 1 }
		_ => { return 0 }
	}
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"@match_arm.",
		"@match_next.",
		"call $orbis_str_eq(",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in match IR\nIR:\n%s", want, ir)
		}
	}
}

func TestResultOkErrAndUnwrap(t *testing.T) {
	src := `
module test
fn safe_div(a: i32, b: i32): Result<i32, string> {
	if b == 0 {
		return Err("division by zero")
	}
	return Ok(a / b)
}

@entry
fn main(): void {
	let r = safe_div(10, 2)
	if r.is_ok() {
		let v = r.unwrap()
	}
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"data $__typeinfo_Result__i32_string",
		"call $orbis_gc_alloc(",
		"storeb 1,",
		"storeb 0,",
		"call $orbis_panic(",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in Result IR\nIR:\n%s", want, ir)
		}
	}
}

func TestArrayLiteralIndexAndLen(t *testing.T) {
	src := `
module test
@entry
fn main(): void {
	let nums = [10, 20, 30]
	nums[1] = 99
	let x = nums[1]
	let n = nums.len()
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"call $orbis_array_alloc(l 3, l 4, l 0)",
		"call $orbis_panic(",
		"loadl",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in array IR\nIR:\n%s", want, ir)
		}
	}
}

func TestArraySlicing(t *testing.T) {
	src := `
module test
@entry
fn main(): void {
	let nums = [1, 2, 3, 4]
	let sub = nums[1..3]
	let n = sub.len()
}
`
	ir := compileIR(t, src)
	if !strings.Contains(ir, "call $orbis_array_slice(") {
		t.Fatalf("expected slice to call $orbis_array_slice\nIR:\n%s", ir)
	}
}

func TestListPushGetPopLen(t *testing.T) {
	src := `
module test
@entry
fn main(): void {
	let items = new List<i32>()
	items.push(10)
	items.push(20)
	let x = items.get(1)
	items.set(0, 99)
	let last = items.pop()
	let n = items.len()
	items.clear()
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"call $orbis_list_new(l 4, l 0)",
		"call $orbis_list_grow(",
		"call $orbis_panic(",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in List IR\nIR:\n%s", want, ir)
		}
	}
}

func TestForEachArrayAndList(t *testing.T) {
	src := `
module test
@entry
fn main(): void {
	let nums = [1, 2, 3]
	var sum: i32 = 0
	for n in nums {
		sum += n
	}

	let items = new List<i32>()
	items.push(10)
	for x in items {
		sum += x
	}
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"@foreach_cond.",
		"@foreach_body.",
		"@foreach_end.",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in for-each IR\nIR:\n%s", want, ir)
		}
	}
}

func TestTempRootingInCallArgs(t *testing.T) {
	src := `
module test
class Item {
	val: i32
}

fn pair(a: Item, b: Item): void {}

@entry
fn main(): void {
	pair(new Item(), new Item())
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"%__gc_frame =l alloc8 32",
		"storel %__gc_frame, $orbis_gc_top",
		"call $pair(",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in temp-rooted IR\nIR:\n%s", want, ir)
		}
	}
	// Verify both temporary GC allocations are pinned into the shadow stack before calling pair.
	firstAlloc := strings.Index(ir, "call $orbis_gc_alloc(")
	secondAlloc := strings.Index(ir[firstAlloc+1:], "call $orbis_gc_alloc(") + firstAlloc + 1
	pinBetween := strings.Contains(ir[firstAlloc:secondAlloc], "add %__gc_frame, 16")
	if !pinBetween {
		t.Fatalf("expected first temporary GC arg to be rooted before second allocation\nIR:\n%s", ir)
	}
}

func TestMatchResultDestructuring(t *testing.T) {
	src := `
module test
fn safe_div(a: i32, b: i32): Result<i32, string> {
	if b == 0 {
		return Err("div0")
	}
	return Ok(a / b)
}

@entry
fn main(): void {
	match safe_div(10, 2) {
		Ok(v) => {
			let x = v + 1
		}
		Err(e) => {
			let msg = e
		}
	}
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"loadub",
		"ceqw",
		"@match_arm.",
		"@match_next.",
		"@match_end.",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in Result match IR\nIR:\n%s", want, ir)
		}
	}
}

func TestStringInterpolation(t *testing.T) {
	okSrc := `
module test
fn report(name: string, count: u64): string {
	return "Hello {name}, count={count}!"
}
`
	ir := compileIR(t, okSrc)
	for _, want := range []string{
		"call $orbis_str_from_u64(",
		"call $orbis_str_concat(",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in interpolation IR\nIR:\n%s", want, ir)
		}
	}

	badSrc := `
module test
@nogc
fn bad(x: u64): string {
	return "x={x}"
}
`
	file, err := parser.Parse(badSrc)
	if err != nil {
		t.Fatalf("parse failed: %v", err)
	}
	if _, err := sema.Check(file); err == nil || !strings.Contains(err.Error(), "@nogc") {
		t.Fatalf("expected @nogc error on interpolated string, got: %v", err)
	}
}

func TestSyscallAttribute(t *testing.T) {
	src := `
module test
@nogc
@syscall
fn on_sys(num: u64, a1: u64, a2: u64, a3: u64, a4: u64, a5: u64): u64 {
	return num
}
`
	ir := compileIR(t, src)
	if !strings.Contains(ir, "export function l $orbis_user_syscall_handler(") {
		t.Fatalf("expected exported $orbis_user_syscall_handler symbol\nIR:\n%s", ir)
	}

	badSig := `
module test
@nogc
@syscall
fn bad(num: u64): u64 {
	return num
}
`
	file, err := parser.Parse(badSig)
	if err != nil {
		t.Fatalf("parse failed: %v", err)
	}
	if _, err := sema.Check(file); err == nil || !strings.Contains(err.Error(), "6 u64 parameters") {
		t.Fatalf("expected signature error for @syscall, got: %v", err)
	}
}

func TestI64Type(t *testing.T) {
	src := `
module test
@nogc
fn neg_cmp(a: i64, b: i64): bool {
	return (a / b) < 0
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"function w $neg_cmp(l %arg_a, l %arg_b)",
		"div ",
		"csltl ",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in i64 IR\nIR:\n%s", want, ir)
		}
	}
}

func TestFunctionPointers(t *testing.T) {
	src := `
module test
@nogc
fn add(a: i32, b: i32): i32 {
	return a + b
}

@nogc
fn apply(cb: fn(i32, i32): i32, x: i32, y: i32): i32 {
	return cb(x, y)
}

@nogc
fn run(): i32 {
	let f: fn(i32, i32): i32 = add
	return apply(f, 2, 3)
}
`
	ir := compileIR(t, src)
	for _, want := range []string{
		"storel $add,",
		"call %t",
	} {
		if !strings.Contains(ir, want) {
			t.Errorf("expected %q in function pointer IR\nIR:\n%s", want, ir)
		}
	}

	badSrc := `
module test
@nogc
fn wrong(a: u64): u64 {
	return a
}

@nogc
fn run(): i32 {
	let f: fn(i32): i32 = wrong
	return f(1)
}
`
	file, err := parser.Parse(badSrc)
	if err != nil {
		t.Fatalf("parse failed: %v", err)
	}
	if _, err := sema.Check(file); err == nil {
		t.Fatalf("expected type mismatch error assigning wrong function signature")
	}
}

func TestCompilerPolishQuirks(t *testing.T) {
	// 1. Newline before *ptr = val must not parse as multiplication.
	derefSrc := `
module test
@nogc
fn write_byte(addr: u64, v: u8): void {
	let p = addr as *u8
	*p = v
}
`
	compileIR(t, derefSrc)

	// 2. Match where every arm returns must not leave an empty @match_end block.
	matchSrc := `
module test
@nogc
fn classify(x: i32): string {
	match x {
		1 => { return "one" }
		2 => { return "two" }
		_ => { return "other" }
	}
}
`
	ir := compileIR(t, matchSrc)
	if strings.Contains(ir, "@match_end.") {
		t.Fatalf("expected no dangling @match_end block when all arms return\nIR:\n%s", ir)
	}
}

func TestLoopAllocHoistedToEntryBlock(t *testing.T) {
	src := `
module test
@nogc
fn fill(base: u64, n: u64): void {
	var i: u64 = 0
	while i < n {
		let p = (base + i * 4) as *u32
		*p = 0 as u32
		i += 1
	}
}
`
	ir := compileIR(t, src)
	bodyIdx := strings.Index(ir, "@while_body.")
	if bodyIdx < 0 {
		t.Fatalf("expected @while_body block in IR\n%s", ir)
	}
	if strings.Contains(ir[bodyIdx:], "alloc8") {
		t.Fatalf("expected no alloc8 inside loop body (must be hoisted to @start)\nIR:\n%s", ir)
	}
}

func TestApEntryAttribute(t *testing.T) {
	src := `
module test
@nogc
@ap_entry
fn ap_main(cpu_id: u64): void {
	return
}
`
	ir := compileIR(t, src)
	if !strings.Contains(ir, "export function $orbis_user_ap_entry(l %arg_cpu_id)") {
		t.Fatalf("expected exported $orbis_user_ap_entry symbol\nIR:\n%s", ir)
	}

	badNoGC := `
module test
@ap_entry
fn ap_main(cpu_id: u64): void {
	return
}
`
	file, err := parser.Parse(badNoGC)
	if err != nil {
		t.Fatalf("parse failed: %v", err)
	}
	if _, err := sema.Check(file); err == nil || !strings.Contains(err.Error(), "@nogc") {
		t.Fatalf("expected @nogc error for @ap_entry, got: %v", err)
	}
}
