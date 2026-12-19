// manifest-check reads module.yaml with the parser of the Prusa Connect Local
// SDK this extension is built against, the way the host reads it at install.
// The marketplace builder reads the manifest line by line only, so a mistake
// would otherwise surface at install or review.
//
//	go run ./tools/manifest-check ../module.yaml   (from extension/tools/manifest-check: go run . ../../module.yaml)
package main

import (
	"fmt"
	"os"

	"github.com/prusa3d/prusa-connect/sdk/manifest"
	"gopkg.in/yaml.v3"
)

func main() {
	if len(os.Args) != 2 {
		fmt.Fprintln(os.Stderr, "usage: manifest-check <module.yaml>")
		os.Exit(2)
	}
	doc, err := os.ReadFile(os.Args[1])
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	m, err := manifest.Parse(os.Args[1], doc, yaml.Unmarshal)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	fmt.Printf("ok: %s %s (%s)\n", m.Name, m.Version, m.Kind)
}
