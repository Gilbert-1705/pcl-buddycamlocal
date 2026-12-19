package main

import (
	"testing"

	"github.com/prusa3d/prusa-connect/sdk/routesapi"
	"github.com/prusa3d/prusa-connect/sdk/wirerpc"
)

// The host refuses a fragment Describe refuses; check it here, where the file
// is written.
func TestOpenAPIFragment(t *testing.T) {
	if _, err := routesapi.Describe(wirerpc.Info{Name: name, Version: release, Contract: wirerpc.Contract}, openapi); err != nil {
		t.Fatal(err)
	}
}
