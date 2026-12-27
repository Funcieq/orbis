package loader

import (
	"fmt"
	"os"
	"path/filepath"

	"github.com/Funcieq/orbis/internal/ast"
	"github.com/Funcieq/orbis/internal/parser"
)

// Load parses the entry file and recursively resolves all `import` declarations
// into entry.Deps without flattening module namespaces.
func Load(entryPath string, searchDirs []string) (*ast.File, error) {
	visited := make(map[string]bool)
	var deps []*ast.File

	var loadOne func(path string, isRoot bool) (*ast.File, error)
	loadOne = func(path string, isRoot bool) (*ast.File, error) {
		abs, err := filepath.Abs(path)
		if err != nil {
			return nil, err
		}
		if visited[abs] {
			return nil, nil
		}
		visited[abs] = true

		src, err := os.ReadFile(abs)
		if err != nil {
			return nil, err
		}
		file, err := parser.Parse(string(src))
		if err != nil {
			return nil, fmt.Errorf("%s: %w", path, err)
		}

		for _, imp := range file.Imports {
			resolved, err := resolveImport(imp, filepath.Dir(abs), searchDirs)
			if err != nil {
				return nil, fmt.Errorf("%s: %w", path, err)
			}
			if _, err := loadOne(resolved, false); err != nil {
				return nil, err
			}
		}

		if !isRoot {
			if file.Module == "" {
				base := filepath.Base(abs)
				file.Module = base[:len(base)-len(filepath.Ext(base))]
			}
			deps = append(deps, file)
		}
		return file, nil
	}

	root, err := loadOne(entryPath, true)
	if err != nil {
		return nil, err
	}
	root.Deps = deps
	return root, nil
}

func resolveImport(imp string, baseDir string, searchDirs []string) (string, error) {
	rel := imp + ".orb"
	candidates := []string{filepath.Join(baseDir, rel)}
	for _, dir := range searchDirs {
		candidates = append(candidates, filepath.Join(dir, rel))
	}
	for _, c := range candidates {
		if info, err := os.Stat(c); err == nil && !info.IsDir() {
			return c, nil
		}
	}
	return "", fmt.Errorf("cannot resolve import %q (searched %v)", imp, candidates)
}
