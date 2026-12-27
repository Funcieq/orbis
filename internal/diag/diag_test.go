package diag

import (
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestFormatDiagnosticWithSnippet(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "sample.orb")
	src := "module test\nfn main(): void {\n    let x: u32 = \"bad\"\n}\n"
	if err := os.WriteFile(path, []byte(src), 0644); err != nil {
		t.Fatal(err)
	}

	out := Format(path, errors.New("3:18: cannot assign string to u32"))
	for _, want := range []string{
		"error: " + path + ":3:18: cannot assign string to u32",
		"3 |     let x: u32 = \"bad\"",
		"^",
	} {
		if !strings.Contains(out, want) {
			t.Errorf("expected %q in formatted diagnostic:\n%s", want, out)
		}
	}
}
