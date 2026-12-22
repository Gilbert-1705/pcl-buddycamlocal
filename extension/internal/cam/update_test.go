package cam

import (
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/sha256"
	"crypto/sha512"
	"crypto/x509"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"math"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/prusa3d/prusa-connect/sdk/routesapi"
)

// payload builds a package payload as scripts/make-update.py does.
func payload(files ...[2]string) []byte {
	var b bytes.Buffer
	for _, f := range files {
		fmt.Fprintf(&b, "%s %d\n%s", f[0], len(f[1]), f[1])
	}

	return b.Bytes()
}

func fakeCamd(n int) string {
	return "\x7fELF\x01\x01" + strings.Repeat("z", n)
}

func signed(t *testing.T, key *ecdsa.PrivateKey, version string, p []byte) []byte {
	t.Helper()

	sum := sha256.Sum256(p)
	h := UpdateHeader{Version: version, Size: int64(len(p)), SHA256: hex.EncodeToString(sum[:])}
	digest := sha512.Sum384(UpdateMessage(h.Version, h.Size, h.SHA256))

	sig, err := ecdsa.SignASN1(rand.Reader, key, digest[:])
	if err != nil {
		t.Fatal(err)
	}

	h.Signature = base64.StdEncoding.EncodeToString(sig)
	line, _ := json.Marshal(h)

	return append(append([]byte(updateMagic), append(line, '\n')...), p...)
}

type upRig struct {
	*rig
	data string
	key  *ecdsa.PrivateKey
}

func newUpRig(t *testing.T) *upRig {
	t.Helper()

	r := newRig(t)
	r.pair()
	r.state(0, "")

	key, _ := ecdsa.GenerateKey(elliptic.P384(), rand.Reader)
	der, _ := x509.MarshalPKIXPublicKey(&key.PublicKey)

	pub, err := ParseUpdateKey(base64.StdEncoding.EncodeToString(der))
	if err != nil {
		t.Fatal(err)
	}

	data := t.TempDir()
	r.svc.SetUpdates(data, pub)

	return &upRig{rig: r, data: data, key: key}
}

func (u *upRig) upload(who string, body []byte) (int, map[string]any) {
	u.t.Helper()

	name := "staged/T" + fmt.Sprint(len(body))
	_ = os.MkdirAll(filepath.Join(u.data, "staged"), 0o700)

	if err := os.WriteFile(filepath.Join(u.data, name), body, 0o600); err != nil {
		u.t.Fatal(err)
	}

	req := httptest.NewRequest("PUT", "/cameras/"+camID+"/update", nil)

	inner, err := routesapi.Request{Method: "PUT", Path: "/", Principal: who, BodyFile: name}.HTTP(context.Background())
	if err != nil {
		u.t.Fatal(err)
	}

	rec := httptest.NewRecorder()
	u.h.ServeHTTP(rec, req.WithContext(inner.Context()))

	out := map[string]any{}
	_ = json.Unmarshal(rec.Body.Bytes(), &out)

	return rec.Code, out
}

func (u *upRig) chunk(sum string, offset int64) (int, []byte) {
	u.t.Helper()

	b, _ := json.Marshal(map[string]any{"camera": camID, "key": camKey, "sha256": sum, "offset": offset})
	req := httptest.NewRequest("POST", "/device/v1/update/chunk", bytes.NewReader(b))
	req.Header.Set("Content-Type", "application/json")

	rec := httptest.NewRecorder()
	u.h.ServeHTTP(rec, req)
	body, _ := io.ReadAll(rec.Body)

	return rec.Code, body
}

func (u *upRig) stateUpdate(firmware string) map[string]any {
	u.t.Helper()

	_, out := u.device("/device/v1/state", map[string]any{
		"camera": camID, "key": camKey, "settings_rev": 0,
		"status": map[string]any{"firmware": firmware, "uptime_s": 1, "fps": 30},
	})
	up, _ := out["update"].(map[string]any)

	return up
}

func TestUpdateIsOfferedFetchedAndFinished(t *testing.T) {
	u := newUpRig(t)
	p := payload([2]string{"camd", fakeCamd(150 << 10)}, [2]string{"lp_app.sh", "#!/bin/sh\necho hi\n"}, [2]string{"VERSION", "0.3.0\n"})
	sum := sha256.Sum256(p)
	hexSum := hex.EncodeToString(sum[:])

	code, out := u.upload(owner, signed(t, u.key, "0.3.0", p))
	if code != 200 {
		t.Fatalf("upload %d %v", code, out)
	}

	offer := u.stateUpdate("0.2.2")
	if offer == nil || offer["sha256"] != hexSum || offer["version"] != "0.3.0" || offer["signature"] == "" {
		t.Fatalf("offer %v", offer)
	}

	// Fetched in 64 KiB pieces, together the payload.
	var got []byte

	for off := int64(0); off < int64(len(p)); off += updateChunk {
		code, part := u.chunk(hexSum, off)
		if code != 200 || len(part) == 0 || len(part) > updateChunk {
			t.Fatalf("chunk at %d: %d, %d bytes", off, code, len(part))
		}

		got = append(got, part...)
	}

	if !bytes.Equal(got, p) {
		t.Fatal("chunks differ from the payload")
	}

	if code, _ := u.chunk(hexSum, int64(len(p))); code != 400 {
		t.Fatalf("past the end: %d", code)
	}

	for _, off := range []int64{-1, math.MinInt64, math.MaxInt64, math.MaxInt32 + 1} {
		if code, _ := u.chunk(hexSum, off); code != 400 {
			t.Fatalf("offset %d: %d", off, code)
		}
	}

	// Another package than the offered one is not served.
	if code, _ := u.chunk(strings.Repeat("0", 64), 0); code != 404 {
		t.Fatalf("other package: %d", code)
	}

	// The page shows the offer.
	_, _, body := u.do(owner, "GET", "/cameras", nil)
	if !strings.Contains(body, `"updates":true`) || !strings.Contains(body, `"version":"0.3.0"`) {
		t.Fatalf("page: %s", body)
	}

	// The camera reports success: the offer and the file go.
	if code, out := u.device("/device/v1/update/result", map[string]any{"camera": camID, "key": camKey, "version": "0.3.0", "ok": true}); code != 200 {
		t.Fatalf("result %d %v", code, out)
	}

	if u.stateUpdate("0.3.0") != nil || u.stateUpdate("0.2.2") != nil {
		t.Fatal("still offered after the result")
	}

	if _, err := os.Stat(filepath.Join(u.data, "updates", hexSum+".bin")); !os.IsNotExist(err) {
		t.Fatalf("package kept: %v", err)
	}
}

func TestUpdateIsNotOfferedToTheRunningVersion(t *testing.T) {
	u := newUpRig(t)
	p := payload([2]string{"camd", fakeCamd(100)}, [2]string{"VERSION", "0.3.0\n"})

	if code, out := u.upload(owner, signed(t, u.key, "0.3.0", p)); code != 200 {
		t.Fatalf("upload %d %v", code, out)
	}

	if u.stateUpdate("0.3.0") != nil {
		t.Fatal("offered to a camera that runs it")
	}
}

func TestUpdatePackagesAreChecked(t *testing.T) {
	u := newUpRig(t)
	other, _ := ecdsa.GenerateKey(elliptic.P384(), rand.Reader)
	good := payload([2]string{"camd", fakeCamd(100)}, [2]string{"VERSION", "0.3.0\n"})

	tamper := signed(t, u.key, "0.3.0", good)
	tamper[len(tamper)-3] ^= 1

	for name, body := range map[string][]byte{
		"other key":       signed(t, other, "0.3.0", good),
		"changed byte":    tamper,
		"no magic":        good,
		"bad version":     signed(t, u.key, "0.3", good),
		"no camd":         signed(t, u.key, "0.3.0", payload([2]string{"VERSION", "0.3.0\n"})),
		"not an ELF":      signed(t, u.key, "0.3.0", payload([2]string{"camd", "#!/bin/sh\nrm -rf /\n"})),
		"foreign file":    signed(t, u.key, "0.3.0", payload([2]string{"camd", fakeCamd(10)}, [2]string{"camera.conf", "wifi_psk=x\n"})),
		"path":            signed(t, u.key, "0.3.0", payload([2]string{"camd", fakeCamd(10)}, [2]string{"../camd", fakeCamd(10)})),
		"twice":           signed(t, u.key, "0.3.0", payload([2]string{"camd", fakeCamd(10)}, [2]string{"camd", fakeCamd(10)})),
		"script no sh":    signed(t, u.key, "0.3.0", payload([2]string{"camd", fakeCamd(10)}, [2]string{"lp_app.sh", "echo\n"})),
		"version differs": signed(t, u.key, "0.3.0", payload([2]string{"camd", fakeCamd(10)}, [2]string{"VERSION", "0.9.9\n"})),
		"size too large":  signed(t, u.key, "0.3.0", []byte("camd 999\n\x7fELF\x01\x01")),
	} {
		code, out := u.upload(owner, body)
		if code != 400 || out["code"] != CodeBadUpdate {
			t.Errorf("%s: %d %v", name, code, out)
		}
	}

	if keys, _ := u.store.List(context.Background(), "upoffer/"); len(keys) != 0 {
		t.Fatalf("offered after refusals: %v", keys)
	}
}

func TestOnlyThePairerUpdates(t *testing.T) {
	u := newUpRig(t)
	body := signed(t, u.key, "0.3.0", payload([2]string{"camd", fakeCamd(10)}))

	for _, who := range []string{other, ""} {
		if code, _ := u.upload(who, body); code == 200 {
			t.Fatalf("%q could upload", who)
		}
	}

	if code, _, _ := u.do(other, "DELETE", "/cameras/"+camID+"/update", nil); code != 403 {
		t.Fatalf("withdraw by another: %d", code)
	}

	if code, _ := u.upload(owner, body); code != 200 {
		t.Fatal("pairer could not upload")
	}

	if code, _, _ := u.do(owner, "DELETE", "/cameras/"+camID+"/update", nil); code != 204 {
		t.Fatalf("withdraw: %d", code)
	}

	if u.stateUpdate("0.2.2") != nil {
		t.Fatal("offered after withdrawal")
	}
}

func TestUpdatesNeedDataAndKey(t *testing.T) {
	u := newUpRig(t)
	body := signed(t, u.key, "0.3.0", payload([2]string{"camd", fakeCamd(10)}))

	pub := &u.key.PublicKey
	u.svc.SetUpdates("", pub)

	if code, out := u.upload(owner, body); code != 503 || out["code"] != CodeUpdateUnavailable {
		t.Fatalf("no data dir: %d %v", code, out)
	}

	u.svc.SetUpdates(u.data, nil)

	if code, out := u.upload(owner, body); code != 503 || out["code"] != CodeUpdateKeyMissing {
		t.Fatalf("no key: %d %v", code, out)
	}

	if _, err := ParseUpdateKey("not a key"); err == nil {
		t.Fatal("garbage key accepted")
	}

	rsa := "MFwwDQYJKoZIhvcNAQEBBQADSwAwSAJBALRiMLAh9iimur8V" // truncated RSA SPKI
	if _, err := ParseUpdateKey(rsa); err == nil {
		t.Fatal("non-P-384 key accepted")
	}
}

func TestChunksNeedTheCamerasKey(t *testing.T) {
	u := newUpRig(t)
	p := payload([2]string{"camd", fakeCamd(10)})
	u.upload(owner, signed(t, u.key, "0.3.0", p))
	sum := sha256.Sum256(p)

	b, _ := json.Marshal(map[string]any{"camera": camID, "key": strings.Repeat("b", 64), "sha256": hex.EncodeToString(sum[:]), "offset": 0})
	req := httptest.NewRequest("POST", "/device/v1/update/chunk", bytes.NewReader(b))
	req.Header.Set("Content-Type", "application/json")

	rec := httptest.NewRecorder()
	u.h.ServeHTTP(rec, req)

	if rec.Code != 403 {
		t.Fatalf("wrong key: %d", rec.Code)
	}
}
