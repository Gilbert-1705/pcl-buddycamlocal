// Command buddycamlocal is the Prusa Connect Local module of BuddyCam Local.
// It serves the cameras' device API and the page's API under
// /api/v1/modules/<namespace>/ (docs/device-api.md). It makes no connection
// of its own: the cameras ask, the module answers.
package main

import (
	"context"
	_ "embed"
	"errors"
	"fmt"
	"maps"
	"os"
	"os/signal"
	"syscall"
	"time"

	"github.com/prusa3d/prusa-connect/sdk/extension"
	"github.com/prusa3d/prusa-connect/sdk/routesapi"
	"github.com/prusa3d/prusa-connect/sdk/stateapi"
	"github.com/prusa3d/prusa-connect/sdk/wire"
	"github.com/prusa3d/prusa-connect/sdk/wirerpc"

	"github.com/gilbert-1705/pcl-buddycamlocal/internal/cam"
)

const (
	name    = "buddycamlocal"
	release = extension.Version("0.3.2")
)

//go:embed openapi.json
var openapi []byte

func main() {
	if err := run(); err != nil {
		fmt.Fprintf(os.Stderr, "%s: %v\n", name, err)
		os.Exit(1)
	}
}

// run writes the handshake line on standard output and serves the host's
// calls until it closes the channel. Standard error is this process's log.
func run() error {
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()

	line, err := wire.Handshake{
		Protocol: wire.ProtocolMajor,
		MinMinor: wire.MinMinor,
		MaxMinor: wire.MaxMinor,
		Address:  wire.StdioAddress,
	}.Line()
	if err != nil {
		return err
	}

	if _, err = os.Stdout.WriteString(line); err != nil {
		return err
	}

	serves := wirerpc.Methods{}

	conn, err := wirerpc.NewConn(stdio{}, wirerpc.Options{Role: wirerpc.RoleChild, Methods: serves})
	if err != nil {
		return err
	}

	svc := cam.New(records{stateapi.NewClient(conn)}, time.Now)

	maps.Copy(serves, wirerpc.Methods{
		wirerpc.MethodInfo: func(context.Context, wirerpc.Call) (any, error) {
			return routesapi.Describe(wirerpc.Info{
				Name:     name,
				Version:  release,
				Contract: wirerpc.Contract,
				Serves:   []wirerpc.Method{wirerpc.MethodConfigure},
			}, openapi)
		},
		// One option, the key update packages are signed with; everything
		// else is set per camera on the page.
		wirerpc.MethodConfigure: wirerpc.ConfigureGranted(func(_ context.Context, held options, grants wirerpc.Grants) error {
			key, err := cam.ParseUpdateKey(held.UpdatePublicKey)
			if err != nil {
				return err
			}

			svc.SetUpdates(grants.Data, key)

			return nil
		}),
		wirerpc.MethodShutdown: func(context.Context, wirerpc.Call) (any, error) { return nil, nil },
		routesapi.MethodServe:  routesapi.Serve(svc.Handler()),
	})

	return conn.Serve(ctx)
}

// options are the module's options (module.yaml).
type options struct {
	// UpdatePublicKey is the ECDSA P-384 public key update packages are
	// signed with, PEM or base64 DER. Empty: no updates.
	UpdatePublicKey string `json:"update_public_key"`
}

// records adapts the host's record store to cam.Store.
type records struct {
	r stateapi.Records
}

func (s records) Get(ctx context.Context, key string) ([]byte, error) {
	v, err := s.r.Get(ctx, stateapi.Key(key))
	if errors.Is(err, stateapi.ErrNoRecord) {
		return nil, cam.ErrNoRecord
	}

	return v.Bytes, err
}

func (s records) Put(ctx context.Context, key string, value []byte) error {
	_, err := s.r.Put(ctx, stateapi.Key(key), value)

	return err
}

func (s records) Delete(ctx context.Context, key string) error {
	err := s.r.Delete(ctx, stateapi.Key(key))
	if errors.Is(err, stateapi.ErrNoRecord) {
		return nil
	}

	return err
}

func (s records) List(ctx context.Context, prefix string) ([]string, error) {
	keys, err := s.r.List(ctx, stateapi.Key(prefix))
	if err != nil {
		return nil, err
	}

	out := make([]string, len(keys))
	for i, k := range keys {
		out[i] = string(k)
	}

	return out, nil
}

// stdio is the channel the host handed this process.
type stdio struct{}

func (stdio) Read(p []byte) (int, error)  { return os.Stdin.Read(p) }
func (stdio) Write(p []byte) (int, error) { return os.Stdout.Write(p) }
func (stdio) Close() error                { return os.Stdin.Close() }
