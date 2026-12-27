package main

import (
	"flag"
	"fmt"
	"os"

	"github.com/Funcieq/orbis/internal/codegen/qbe"
	"github.com/Funcieq/orbis/internal/diag"
	"github.com/Funcieq/orbis/internal/loader"
	"github.com/Funcieq/orbis/internal/sema"
)

func main() {
	outPath := flag.String("o", "", "output QBE IR (.ssa) file path")
	stdDir := flag.String("I", "std", "stdlib/import search directory")
	flag.Parse()

	if flag.NArg() != 1 {
		fmt.Fprintln(os.Stderr, "usage: orbisc [-o output.ssa] [-I std] <input.orb>")
		os.Exit(2)
	}
	inPath := flag.Arg(0)

	var searchDirs []string
	if *stdDir != "" {
		searchDirs = append(searchDirs, *stdDir)
	}

	file, err := loader.Load(inPath, searchDirs)
	if err != nil {
		fmt.Fprint(os.Stderr, diag.Format(inPath, err))
		os.Exit(1)
	}

	checked, err := sema.Check(file)
	if err != nil {
		fmt.Fprint(os.Stderr, diag.Format(inPath, err))
		os.Exit(1)
	}

	ir, err := qbe.Emit(checked)
	if err != nil {
		fmt.Fprintf(os.Stderr, "orbisc: codegen error: %v\n", err)
		os.Exit(1)
	}

	if *outPath == "" {
		fmt.Print(ir)
		return
	}
	if err := os.WriteFile(*outPath, []byte(ir), 0644); err != nil {
		fmt.Fprintf(os.Stderr, "orbisc: %v\n", err)
		os.Exit(1)
	}
}
