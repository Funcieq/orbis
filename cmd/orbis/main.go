package main

import (
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
)

const version = "0.8.0"

const starterTemplate = `module main

import console
import fb
import gc
import input
import mem
import serial
import time

@entry
fn kmain(): void {
    console.init()
    console.println("Welcome to my Orbis OS!")
    console.print("RAM usable: ")
    console.print_u64(mem.total_mb())
    console.println(" MiB")
    console.println("Type 'help' or 'halt'.")
    serial.writeln("BOOT OK")

    while true {
        console.set_color(fb.rgb(56, 189, 248), fb.rgb(0, 0, 0))
        console.print("os> ")
        console.set_color(fb.rgb(229, 229, 229), fb.rgb(0, 0, 0))

        let cmd = input.read_line()
        match cmd {
            "" => {}
            "help" => {
                console.println("Commands: help, mem, gc, uptime, clear, halt")
            }
            "mem" => {
                console.print("Free RAM: ")
                console.print_u64(mem.free_mb())
                console.println(" MiB")
            }
            "gc" => {
                console.print("GC collections: ")
                console.print_u64(gc.collections())
                console.println("")
            }
            "uptime" => {
                console.print("Uptime: ")
                console.print_u64(time.uptime_ms())
                console.println(" ms")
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

func main() {
	if len(os.Args) < 2 {
		usage()
		os.Exit(2)
	}
	switch os.Args[1] {
	case "version", "-v", "--version":
		fmt.Printf("orbis toolkit v%s\n", version)
	case "new":
		if len(os.Args) != 3 {
			die("usage: orbis new <project-dir>")
		}
		cmdNew(os.Args[2])
	case "build":
		src := "examples/hello/kernel.orb"
		if len(os.Args) >= 3 {
			src = os.Args[2]
		}
		isoPath := cmdBuild(src)
		fmt.Printf("[orbis] built %s\n", isoPath)
	case "run":
		src := "examples/hello/kernel.orb"
		if len(os.Args) >= 3 {
			src = os.Args[2]
		}
		isoPath := cmdBuild(src)
		cmdRun(isoPath)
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
	fmt.Println("  orbis new <dir>          Create a new bootable Orbis OS project")
	fmt.Println("  orbis build [file.orb]   Compile kernel and build build/orbis.iso")
	fmt.Println("  orbis run [file.orb]     Build and boot the OS in QEMU")
	fmt.Println("  orbis version            Print toolkit version")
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

func cmdNew(dir string) {
	if err := os.MkdirAll(dir, 0755); err != nil {
		die("cannot create directory %s: %v", dir, err)
	}
	target := filepath.Join(dir, "kernel.orb")
	if _, err := os.Stat(target); err == nil {
		die("%s already exists", target)
	}
	if err := os.WriteFile(target, []byte(starterTemplate), 0644); err != nil {
		die("cannot write %s: %v", target, err)
	}
	fmt.Printf("[orbis] created %s\n", target)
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

func cmdBuild(kernelSrc string) string {
	root := findToolkitRoot()
	stdDir := filepath.Join(root, "std")
	rtDir := filepath.Join(root, "runtime")
	limineConf := filepath.Join(root, "tools", "limine.conf")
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

	fmt.Printf("[orbis] compiling %s...\n", kernelSrc)
	run(orbiscBin, "-I", stdDir, "-o", ssa, kernelSrc)
	run("qbe", "-t", "amd64_sysv", "-o", asm, ssa)
	run("as", "--64", "-o", obj, asm)

	rtCSrcs := []string{"boot.c", "io.c", "fb.c", "console.c", "keyboard.c", "interrupts.c", "pmm.c", "vmm.c", "elf.c", "ramfs.c", "rtc.c", "pci.c", "ata.c", "sched.c", "gc.c"}
	rtObjs := make([]string, 0, len(rtCSrcs)+1)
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
	copyFile(limineConf, filepath.Join(isoRoot, "boot", "limine", "limine.conf"))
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

func cmdRun(isoPath string) {
	args := []string{"-M", "q35", "-m", "256M", "-cdrom", isoPath, "-serial", "stdio"}
	if hasQemuGTK() {
		args = append(args, "-display", "gtk")
	} else {
		args = append(args, "-display", "none", "-no-reboot")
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
