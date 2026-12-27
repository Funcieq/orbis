package main

import (
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
)

const version = "0.9.0"

const starterTemplate = `module main

import console
import fb
import gc
import input
import mem
import pci
import rtc
import serial
import smp
import time

@entry
fn kmain(): void {
    console.init()
    console.println("Welcome to my Orbis OS!")
    console.println("RAM usable: {mem.total_mb()} MiB | CPUs: {smp.online_count()}/{smp.cpu_count()}")
    console.println("PCI devices: {pci.count()} | Type 'help' or 'halt'.")
    serial.writeln("BOOT OK")

    while true {
        console.set_color(fb.rgb(56, 189, 248), fb.rgb(0, 0, 0))
        console.print("os> ")
        console.set_color(fb.rgb(229, 229, 229), fb.rgb(0, 0, 0))

        let cmd = input.read_line()
        match cmd {
            "" => {}
            "help" => {
                console.println("Commands: help, mem, cpus, date, gc, uptime, clear, halt")
            }
            "mem" => {
                console.println("Free RAM: {mem.free_mb()} MiB")
            }
            "cpus" => {
                console.println("CPUs online: {smp.online_count()}/{smp.cpu_count()}")
            }
            "date" => {
                console.println("{rtc.year()}-{rtc.month()}-{rtc.day()} {rtc.hour()}:{rtc.minute()}:{rtc.second()} UTC")
            }
            "gc" => {
                console.println("GC collections: {gc.collections()}")
            }
            "uptime" => {
                console.println("Uptime: {time.uptime_ms()} ms")
            }
            "clear" => {
                console.clear()
            }
            "halt" => {
                console.println("Halting.")
                return
            }
            _ => {
                console.println("Unknown command: " + cmd)
            }
        }
    }
}
`

const guiTemplate = `module main

import canvas
import fb
import font
import mem
import mouse
import serial
import time
import ui

@entry
fn kmain(): void {
    let c = canvas.create()
    if !c.valid() {
        serial.writeln("GUI FAIL: out of memory")
        return
    }
    defer c.destroy()

    let f_big = font.default()
    let f_ui = font.compact()
    let desktop = fb.rgb(15, 23, 42)
    let win_bg = fb.rgb(24, 34, 53)
    let win_bar = fb.rgb(30, 41, 59)
    let accent = fb.rgb(56, 189, 248)
    let cursor = fb.rgb(255, 255, 255)

    let wx = c.width / 8
    let wy = c.height / 8
    let ww = (c.width * 3) / 4
    let wh = (c.height * 3) / 4

    let btn_quit = ui.button(wx + 24, wy + wh - 42, 90, 24, "Quit", f_ui)
    btn_quit.border = fb.rgb(248, 113, 113)
    let bar_ram = ui.progress_bar(wx + 24, wy + 116, 200, 12, mem.used_bytes(), mem.total_bytes(), fb.rgb(74, 222, 128))

    c.clear(desktop)
    c.draw_window(wx, wy, ww, wh, 26, win_bg, win_bar, accent)
    c.draw_string(f_ui, wx + 60, wy + 9, "My Orbis GUI OS", fb.rgb(226, 232, 240), 1)
    c.draw_string(f_big, wx + 24, wy + 50, "Hello, GUI!", accent, 2)
    c.draw_string(f_ui, wx + 24, wy + 102, "RAM Usage", fb.rgb(148, 163, 184), 1)
    bar_ram.draw(c)
    btn_quit.draw(c, false)
    c.display()
    serial.writeln("GUI BOOT OK")

    var last_x = mouse.x()
    var last_y = mouse.y()
    var was_left = false
    var last_hover = false
    var running = true
    fb.fill_rect(last_x as u32, last_y as u32, 8, 8, cursor)

    while running && !mouse.right() {
        let mx = mouse.x()
        let my = mouse.y()
        let left = mouse.left()
        let moved = mx != last_x || my != last_y
        let hovered = btn_quit.hovered(mx, my)

        if btn_quit.clicked(mx, my, left, was_left) {
            running = false
        } else if moved || hovered != last_hover {
            if moved {
                c.display_rect(last_x, last_y, 8, 8)
            }
            if hovered != last_hover {
                btn_quit.draw(c, hovered)
                c.display_rect(btn_quit.bounds.x, btn_quit.bounds.y, btn_quit.bounds.w, btn_quit.bounds.h)
            }
            fb.fill_rect(mx as u32, my as u32, 8, 8, cursor)
        }
        last_x = mx
        last_y = my
        was_left = left
        last_hover = hovered
        time.sleep_ms(10)
    }
}
`

const minimalTemplate = `module main

import console
import mem
import serial

@entry
fn kmain(): void {
    console.init()
    console.println("Hello from minimal Orbis OS!")
    console.println("Usable RAM: {mem.total_mb()} MiB")
    serial.writeln("MINIMAL BOOT OK")
}
`

type buildOpts struct {
	kernelSrc string
	name      string
	modules   []string
	smp       string
	headless  bool
}

func parseBuildOpts(args []string) buildOpts {
	opts := buildOpts{
		kernelSrc: "examples/hello/kernel.orb",
		smp:       "4",
	}
	for i := 0; i < len(args); i++ {
		switch args[i] {
		case "--name":
			if i+1 >= len(args) {
				die("--name requires a value")
			}
			i++
			opts.name = args[i]
		case "--module":
			if i+1 >= len(args) {
				die("--module requires a file path")
			}
			i++
			opts.modules = append(opts.modules, args[i])
		case "--smp":
			if i+1 >= len(args) {
				die("--smp requires a CPU count")
			}
			i++
			opts.smp = args[i]
		case "--headless":
			opts.headless = true
		default:
			if strings.HasPrefix(args[i], "-") {
				die("unknown flag %q", args[i])
			}
			opts.kernelSrc = args[i]
		}
	}
	if opts.name == "" {
		dir := filepath.Base(filepath.Dir(mustAbs(opts.kernelSrc)))
		if dir == "" || dir == "." || dir == "/" {
			opts.name = "Orbis OS"
		} else {
			opts.name = "Orbis OS (" + dir + ")"
		}
	}
	return opts
}

func main() {
	if len(os.Args) < 2 {
		usage()
		os.Exit(2)
	}
	switch os.Args[1] {
	case "version", "-v", "--version":
		fmt.Printf("orbis toolkit v%s\n", version)
	case "doctor":
		cmdDoctor()
	case "templates":
		fmt.Println("Available templates for 'orbis new':")
		fmt.Println("  shell    Interactive terminal OS with RTC, PCI, SMP, GC (default)")
		fmt.Println("  gui      Double-buffered Canvas window, PS/2 mouse, UI button, RAM bar")
		fmt.Println("  minimal  Minimal bare-metal kernel with console + serial")
	case "new":
		tmpl := "shell"
		dir := ""
		for i := 2; i < len(os.Args); i++ {
			if os.Args[i] == "--template" || os.Args[i] == "-t" {
				if i+1 >= len(os.Args) {
					die("--template requires a name (shell, gui, minimal)")
				}
				i++
				tmpl = os.Args[i]
			} else if strings.HasPrefix(os.Args[i], "-") {
				die("unknown flag %q", os.Args[i])
			} else {
				dir = os.Args[i]
			}
		}
		if dir == "" {
			die("usage: orbis new [--template shell|gui|minimal] <project-dir>")
		}
		cmdNew(dir, tmpl)
	case "build":
		opts := parseBuildOpts(os.Args[2:])
		isoPath := cmdBuild(opts)
		fmt.Printf("[orbis] built %s\n", isoPath)
	case "run":
		opts := parseBuildOpts(os.Args[2:])
		isoPath := cmdBuild(opts)
		cmdRun(isoPath, opts)
	case "help", "-h", "--help":
		usage()
	default:
		fmt.Fprintf(os.Stderr, "orbis: unknown command %q\n\n", os.Args[1])
		usage()
		os.Exit(2)
	}
}

func usage() {
	fmt.Println("orbis - Orbis OSDev Toolkit CLI")
	fmt.Println()
	fmt.Println("Usage:")
	fmt.Println("  orbis new [--template T] <dir>  Create a new bootable Orbis OS project")
	fmt.Println("  orbis templates                 List available project templates")
	fmt.Println("  orbis build [opts] [file.orb]   Compile kernel and build build/orbis.iso")
	fmt.Println("  orbis run [opts] [file.orb]     Build and boot the OS in QEMU")
	fmt.Println("  orbis doctor                    Check required toolchain dependencies")
	fmt.Println("  orbis version                   Print toolkit version")
	fmt.Println()
	fmt.Println("Options for build/run:")
	fmt.Println("  --name <title>     Boot menu title (auto-generated by default)")
	fmt.Println("  --module <file>    Attach a Limine boot module (repeatable)")
	fmt.Println("  --smp <N>          Number of QEMU CPU cores (default: 4)")
	fmt.Println("  --headless         Boot QEMU with -serial stdio -display none -no-reboot")
}

func die(format string, args ...any) {
	fmt.Fprintf(os.Stderr, "orbis: "+format+"\n", args...)
	os.Exit(1)
}

func run(name string, args ...string) {
	cmd := exec.Command(name, args...)
	cmd.Stdout = os.Stdout
	cmd.Stderr = os.Stderr
	if err := cmd.Run(); err != nil {
		die("command failed (%s %s): %v", name, strings.Join(args, " "), err)
	}
}

func cmdDoctor() {
	tools := []string{"go", "qbe", "gcc", "as", "ld", "xorriso", "limine", "qemu-system-x86_64"}
	ok := true
	for _, t := range tools {
		if path, err := exec.LookPath(t); err == nil {
			fmt.Printf("  [ok]      %-20s %s\n", t, path)
		} else {
			fmt.Printf("  [missing] %-20s not found in PATH\n", t)
			ok = false
		}
	}
	limineDir := os.Getenv("LIMINE_DIR")
	if limineDir == "" {
		limineDir = "/usr/share/limine"
	}
	limineFiles := []string{"limine-bios.sys", "limine-bios-cd.bin", "limine-uefi-cd.bin", "BOOTX64.EFI", "BOOTIA32.EFI"}
	for _, f := range limineFiles {
		p := filepath.Join(limineDir, f)
		if _, err := os.Stat(p); err == nil {
			fmt.Printf("  [ok]      %-20s %s\n", f, p)
		} else {
			fmt.Printf("  [missing] %-20s expected at %s\n", f, p)
			ok = false
		}
	}
	if !ok {
		os.Exit(1)
	}
	fmt.Println("[orbis] environment ready.")
}

func cmdNew(dir string, tmpl string) {
	var body string
	switch tmpl {
	case "shell":
		body = starterTemplate
	case "gui":
		body = guiTemplate
	case "minimal":
		body = minimalTemplate
	default:
		die("unknown template %q (available: shell, gui, minimal)", tmpl)
	}
	if err := os.MkdirAll(dir, 0755); err != nil {
		die("cannot create directory %s: %v", dir, err)
	}
	target := filepath.Join(dir, "kernel.orb")
	if _, err := os.Stat(target); err == nil {
		die("%s already exists", target)
	}
	if err := os.WriteFile(target, []byte(body), 0644); err != nil {
		die("cannot write %s: %v", target, err)
	}
	fmt.Printf("[orbis] created %s (template: %s)\n", target, tmpl)
	fmt.Printf("[orbis] run: orbis run %s\n", target)
}

func findToolkitRoot() string {
	// Prefer current directory if runtime/ and std/ exist here.
	if isToolkitRoot(".") {
		return "."
	}
	// Otherwise check relative to executable (e.g. <root>/build/orbis).
	if exe, err := os.Executable(); err == nil {
		dir := filepath.Dir(exe)
		for _, cand := range []string{dir, filepath.Dir(dir)} {
			if isToolkitRoot(cand) {
				return cand
			}
		}
	}
	die("cannot locate Orbis toolkit root (expected runtime/ and std/)")
	return ""
}

func isToolkitRoot(dir string) bool {
	rt, err1 := os.Stat(filepath.Join(dir, "runtime"))
	st, err2 := os.Stat(filepath.Join(dir, "std"))
	return err1 == nil && rt.IsDir() && err2 == nil && st.IsDir()
}

func cmdBuild(opts buildOpts) string {
	root := findToolkitRoot()
	stdDir := filepath.Join(root, "std")
	rtDir := filepath.Join(root, "runtime")
	limineDir := os.Getenv("LIMINE_DIR")
	if limineDir == "" {
		limineDir = "/usr/share/limine"
	}

	outDir := "build"
	if err := os.MkdirAll(outDir, 0755); err != nil {
		die("cannot create build dir: %v", err)
	}

	orbiscBin := filepath.Join(outDir, "orbisc")
	fmt.Println("[orbis] building compiler...")
	run("go", "build", "-C", root, "-o", mustAbs(orbiscBin), "./cmd/orbisc")

	ssa := filepath.Join(outDir, "kernel.ssa")
	asm := filepath.Join(outDir, "kernel.s")
	obj := filepath.Join(outDir, "kernel.o")
	elf := filepath.Join(outDir, "kernel.elf")
	iso := filepath.Join(outDir, "orbis.iso")

	fmt.Printf("[orbis] compiling %s...\n", opts.kernelSrc)
	run(orbiscBin, "-I", stdDir, "-o", ssa, opts.kernelSrc)
	run("qbe", "-t", "amd64_sysv", "-o", asm, ssa)
	run("as", "--64", "-o", obj, asm)

	rtCSrcs := []string{
		"boot.c", "io.c", "fb.c", "font.c", "console.c", "keyboard.c", "mouse.c", "interrupts.c",
		"pmm.c", "vmm.c",
		"sched.c", "smp.c", "sync.c", "gc.c",
	}
	rtObjs := make([]string, 0, len(rtCSrcs)+2)
	cflags := []string{
		"-std=c11", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
		"-ffreestanding", "-fno-stack-protector", "-fno-stack-check", "-fno-lto",
		"-fno-PIC", "-mno-80387", "-mno-mmx", "-mno-sse", "-mno-sse2", "-mno-red-zone",
		"-mcmodel=kernel", "-I" + rtDir,
	}
	fmt.Println("[orbis] building freestanding runtime...")
	for _, f := range rtCSrcs {
		o := filepath.Join(outDir, "rt_"+strings.TrimSuffix(f, ".c")+".o")
		args := append(append([]string{}, cflags...), "-c", filepath.Join(rtDir, f), "-o", o)
		run("gcc", args...)
		rtObjs = append(rtObjs, o)
	}
	isrObj := filepath.Join(outDir, "rt_isr_stubs.o")
	run("as", "--64", "-o", isrObj, filepath.Join(rtDir, "isr_stubs.s"))
	rtObjs = append(rtObjs, isrObj)
	swObj := filepath.Join(outDir, "rt_sched_switch.o")
	run("as", "--64", "-o", swObj, filepath.Join(rtDir, "sched_switch.s"))
	rtObjs = append(rtObjs, swObj)

	ldArgs := append([]string{
		"-m", "elf_x86_64", "-nostdlib", "-static", "-z", "max-page-size=0x1000",
		"--gc-sections", "-T", filepath.Join(rtDir, "linker.ld"), "-o", elf,
	}, rtObjs...)
	ldArgs = append(ldArgs, obj)
	run("ld", ldArgs...)

	fmt.Println("[orbis] packaging Limine ISO...")
	isoRoot := filepath.Join(outDir, "iso_root")
	_ = os.RemoveAll(isoRoot)
	_ = os.MkdirAll(filepath.Join(isoRoot, "boot", "limine"), 0755)
	_ = os.MkdirAll(filepath.Join(isoRoot, "EFI", "BOOT"), 0755)
	copyFile(elf, filepath.Join(isoRoot, "boot", "kernel.elf"))

	var limineConf strings.Builder
	fmt.Fprintf(&limineConf, "timeout: 0\nserial: yes\n\n/%s\n    protocol: limine\n    path: boot():/boot/kernel.elf\n", opts.name)
	for _, mod := range opts.modules {
		base := filepath.Base(mod)
		copyFile(mod, filepath.Join(isoRoot, "boot", base))
		fmt.Fprintf(&limineConf, "    module_path: boot():/boot/%s\n", base)
	}
	if err := os.WriteFile(filepath.Join(isoRoot, "boot", "limine", "limine.conf"), []byte(limineConf.String()), 0644); err != nil {
		die("cannot write generated limine.conf: %v", err)
	}

	for _, f := range []string{"limine-bios.sys", "limine-bios-cd.bin", "limine-uefi-cd.bin"} {
		copyFile(filepath.Join(limineDir, f), filepath.Join(isoRoot, "boot", "limine", f))
	}
	for _, f := range []string{"BOOTX64.EFI", "BOOTIA32.EFI"} {
		copyFile(filepath.Join(limineDir, f), filepath.Join(isoRoot, "EFI", "BOOT", f))
	}

	run("xorriso", "-as", "mkisofs", "-R", "-r", "-J",
		"-b", "boot/limine/limine-bios-cd.bin",
		"-no-emul-boot", "-boot-load-size", "4", "-boot-info-table", "-hfsplus",
		"-apm-block-size", "2048", "--efi-boot", "boot/limine/limine-uefi-cd.bin",
		"-efi-boot-part", "--efi-boot-image", "--protective-msdos-label",
		isoRoot, "-o", iso)
	run("limine", "bios-install", iso)
	return iso
}

func cmdRun(isoPath string, opts buildOpts) {
	args := []string{"-M", "q35", "-smp", opts.smp, "-m", "256M", "-cdrom", isoPath, "-serial", "stdio"}
	if opts.headless || !hasQemuGTK() {
		args = append(args, "-display", "none", "-no-reboot")
	} else {
		args = append(args, "-display", "gtk")
	}
	fmt.Printf("[orbis] launching QEMU (%s)...\n", strings.Join(args, " "))
	run("qemu-system-x86_64", args...)
}

func hasQemuGTK() bool {
	out, err := exec.Command("qemu-system-x86_64", "-display", "help").Output()
	return err == nil && strings.Contains(string(out), "gtk")
}

func copyFile(src, dst string) {
	data, err := os.ReadFile(src)
	if err != nil {
		die("copy %s: %v", src, err)
	}
	if err := os.WriteFile(dst, data, 0644); err != nil {
		die("copy to %s: %v", dst, err)
	}
}

func mustAbs(p string) string {
	abs, err := filepath.Abs(p)
	if err != nil {
		die("abs %s: %v", p, err)
	}
	return abs
}
