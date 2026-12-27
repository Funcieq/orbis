package diag

import (
	"fmt"
	"os"
	"strconv"
	"strings"
)

// Format enriches a "line:col: message" error (optionally prefixed with "file: ")
// with the offending source line and a caret pointing at the column.
func Format(defaultFile string, err error) string {
	if err == nil {
		return ""
	}
	raw := err.Error()
	file := defaultFile
	rest := raw

	// Handle loader errors prefixed with "<path>: <line>:<col>: <msg>".
	if idx := strings.Index(rest, ": "); idx > 0 {
		prefix := rest[:idx]
		after := rest[idx+2:]
		if _, _, _, ok := parseLineColMsg(after); ok {
			file = prefix
			rest = after
		}
	}

	line, col, msg, ok := parseLineColMsg(rest)
	if !ok {
		return fmt.Sprintf("error: %s: %s\n", file, raw)
	}

	src, readErr := os.ReadFile(file)
	if readErr != nil {
		return fmt.Sprintf("error: %s:%d:%d: %s\n", file, line, col, msg)
	}

	lines := strings.Split(string(src), "\n")
	if line < 1 || line > len(lines) {
		return fmt.Sprintf("error: %s:%d:%d: %s\n", file, line, col, msg)
	}

	srcLine := strings.ReplaceAll(lines[line-1], "\t", "    ")
	// Adjust visual column for expanded tabs in the prefix.
	rawLine := lines[line-1]
	visCol := 0
	for i := 0; i < col-1 && i < len(rawLine); i++ {
		if rawLine[i] == '\t' {
			visCol += 4
		} else {
			visCol++
		}
	}

	gutter := fmt.Sprintf("%4d", line)
	pad := strings.Repeat(" ", len(gutter))
	caret := strings.Repeat(" ", visCol) + "^"

	return fmt.Sprintf("error: %s:%d:%d: %s\n%s | %s\n%s | %s\n",
		file, line, col, msg,
		gutter, srcLine,
		pad, caret,
	)
}

func parseLineColMsg(s string) (line int, col int, msg string, ok bool) {
	firstColon := strings.IndexByte(s, ':')
	if firstColon <= 0 {
		return 0, 0, "", false
	}
	l, err := strconv.Atoi(s[:firstColon])
	if err != nil || l < 1 {
		return 0, 0, "", false
	}
	rem := s[firstColon+1:]
	secondColon := strings.IndexByte(rem, ':')
	if secondColon <= 0 {
		return 0, 0, "", false
	}
	c, err := strconv.Atoi(rem[:secondColon])
	if err != nil || c < 1 {
		return 0, 0, "", false
	}
	return l, c, strings.TrimSpace(rem[secondColon+1:]), true
}
