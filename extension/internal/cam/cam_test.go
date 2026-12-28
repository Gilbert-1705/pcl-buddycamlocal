package cam

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/prusa3d/prusa-connect/sdk/routesapi"
)

const (
	camID  = "cam_0123456789ab"
	owner  = "user:owner"
	other  = "user:other"
	goodPw = "correct horse battery"
)

var camKey = strings.Repeat("a1", 32)

type memStore struct {
	mu sync.Mutex
	m  map[string][]byte
}

func (s *memStore) Get(_ context.Context, k string) ([]byte, error) {
	s.mu.Lock()
	defer s.mu.Unlock()

	v, ok := s.m[k]
	if !ok {
		return nil, ErrNoRecord
	}

	return v, nil
}

func (s *memStore) Put(_ context.Context, k string, v []byte) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.m[k] = append([]byte(nil), v...)

	return nil
}

func (s *memStore) Delete(_ context.Context, k string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	delete(s.m, k)

	return nil
}

func (s *memStore) List(_ context.Context, prefix string) ([]string, error) {
	s.mu.Lock()
	defer s.mu.Unlock()

	var out []string

	for k := range s.m {
		if strings.HasPrefix(k, prefix) {
			out = append(out, k)
		}
	}

	return out, nil
}

type rig struct {
	t     *testing.T
	store *memStore
	svc   *Service
	h     http.Handler
	now   time.Time
}

func newRig(t *testing.T) *rig {
	t.Helper()

	r := &rig{t: t, store: &memStore{m: map[string][]byte{}}, now: time.Date(2026, 12, 19, 15, 0, 0, 0, time.UTC)}
	r.svc = New(r.store, func() time.Time { return r.now })
	r.h = r.svc.Handler()

	return r
}

// do sends a request as a person and decodes the JSON answer.
func (r *rig) do(principal, method, path string, body any) (int, map[string]any, string) {
	r.t.Helper()

	var rd *strings.Reader

	if body != nil {
		raw, _ := json.Marshal(body)
		rd = strings.NewReader(string(raw))
	} else {
		rd = strings.NewReader("")
	}

	req := httptest.NewRequest(method, path, rd)
	if body != nil {
		req.Header.Set("Content-Type", "application/json")
	}

	inner, err := routesapi.Request{Method: http.MethodGet, Path: "/", Principal: principal}.HTTP(context.Background())
	if err != nil {
		r.t.Fatal(err)
	}

	rec := httptest.NewRecorder()
	r.h.ServeHTTP(rec, req.WithContext(inner.Context()))

	out := map[string]any{}
	_ = json.Unmarshal(rec.Body.Bytes(), &out)

	return rec.Code, out, rec.Body.String()
}

func (r *rig) device(path string, body map[string]any) (int, map[string]any) {
	r.t.Helper()

	// Public routes: the host passes no caller.
	code, out, _ := r.do("", http.MethodPost, path, body)

	return code, out
}

func (r *rig) pair() {
	r.t.Helper()

	hello := map[string]any{"camera": camID, "key": camKey, "pair_code": "482913", "firmware": "0.2.0", "ip": "192.168.1.20"}
	if code, out := r.device("/device/v1/hello", hello); code != 403 || out["code"] != CodePairingRequired {
		r.t.Fatalf("hello unpaired: %d %v", code, out)
	}

	if code, _, body := r.do(owner, "POST", "/cameras/"+camID+"/pair", map[string]any{"code": "482913"}); code != 200 {
		r.t.Fatalf("pair: %d %s", code, body)
	}
}

func (r *rig) state(rev int, settingsError string) map[string]any {
	r.t.Helper()

	code, out := r.device("/device/v1/state", map[string]any{
		"camera": camID, "key": camKey, "settings_rev": rev,
		"status": map[string]any{"firmware": "0.2.0", "uptime_s": 60, "fps": 30, "mem_available_kb": 6100,
			"rssi_dbm": -55, "ip": "192.168.1.20", "settings_error": settingsError},
	})
	if code != 200 {
		r.t.Fatalf("state: %d %v", code, out)
	}

	return out
}

func TestPairingThenStatus(t *testing.T) {
	r := newRig(t)

	// Nothing speaks for an unpaired camera.
	if code, out := r.device("/device/v1/state", map[string]any{"camera": camID, "key": camKey}); code != 403 ||
		out["code"] != CodePairingRequired {
		t.Fatalf("state unpaired: %d %v", code, out)
	}

	r.pair()

	// Only the key's hash is stored.
	if stored := string(r.store.m["pair/"+camID]); strings.Contains(stored, camKey) {
		t.Fatalf("key stored in clear: %s", stored)
	}

	// Another key is refused.
	if code, out := r.device("/device/v1/state", map[string]any{"camera": camID, "key": strings.Repeat("b2", 32)}); code != 403 ||
		out["code"] != CodeKeyRefused {
		t.Fatalf("other key: %d %v", code, out)
	}

	r.state(0, "")

	_, _, body := r.do(owner, "GET", "/cameras", nil)
	if !strings.Contains(body, `"online":true`) || !strings.Contains(body, `"fps":30`) ||
		!strings.Contains(body, `"may_change":true`) || strings.Contains(body, camKey) {
		t.Fatalf("cameras: %s", body)
	}

	// Another person sees it, but may not change it.
	_, _, body = r.do(other, "GET", "/cameras", nil)
	if !strings.Contains(body, `"may_change":false`) {
		t.Fatalf("cameras as other: %s", body)
	}

	// Offline after 30 s without a report.
	r.now = r.now.Add(31 * time.Second)
	if _, _, body = r.do(owner, "GET", "/cameras", nil); !strings.Contains(body, `"online":false`) {
		t.Fatalf("still online: %s", body)
	}
}

func TestSettingsReachTheCameraAndThePasswordIsDropped(t *testing.T) {
	r := newRig(t)
	r.pair()
	r.state(0, "")

	in := map[string]any{"still_quality": 90, "flip": 3, "width": 1280, "height": 720, "still_password": goodPw,
		"rtsp": 1, "rtsp_fps": 10, "rtsp_kbps": 1500}

	// Only the person who paired it.
	if code, out, _ := r.do(other, "PUT", "/cameras/"+camID+"/settings", in); code != 403 || out["code"] != CodeNotYourPairing {
		t.Fatalf("settings as other: %d %v", code, out)
	}

	if code, out, _ := r.do(owner, "PUT", "/cameras/"+camID+"/settings", in); code != 200 || out["settings_rev"] != 1.0 {
		t.Fatalf("settings: %d %v", code, out)
	}

	// The page never shows the password, only that one is on its way.
	_, _, body := r.do(owner, "GET", "/cameras", nil)
	if strings.Contains(body, goodPw) || !strings.Contains(body, `"password_pending":true`) {
		t.Fatalf("cameras: %s", body)
	}

	// The camera gets everything, password included.
	out := r.state(0, "")
	s, _ := out["settings"].(map[string]any)
	if out["settings_rev"] != 1.0 || s["still_quality"] != 90.0 || s["still_password"] != goodPw || s["width"] != 1280.0 ||
		s["rtsp"] != 1.0 || s["rtsp_fps"] != 10.0 || s["rtsp_kbps"] != 1500.0 {
		t.Fatalf("state answer: %v", out)
	}

	// A camera that could not apply it keeps getting it.
	if out = r.state(0, "still_quality"); out["settings"] == nil {
		t.Fatalf("settings not sent again: %v", out)
	}

	// Applied: nothing more is sent and the password is gone from the store.
	if out = r.state(1, ""); out["settings"] != nil {
		t.Fatalf("settings sent again: %v", out)
	}

	if stored := string(r.store.m["camera/"+camID]); strings.Contains(stored, goodPw) || !strings.Contains(stored, "password_set_at") {
		t.Fatalf("stored: %s", stored)
	}

	// A later change carries no password.
	r.do(owner, "PUT", "/cameras/"+camID+"/settings", map[string]any{"led": 0})
	if s, _ = r.state(1, "")["settings"].(map[string]any); s["led"] != 0.0 || s["still_password"] != nil || s["still_quality"] != nil {
		t.Fatalf("second change: %v", s)
	}
}

func TestSettingsAreChecked(t *testing.T) {
	r := newRig(t)
	r.pair()

	for _, c := range []struct {
		in  map[string]any
		key string
	}{
		{map[string]any{"still_quality": 100}, "still_quality"},
		{map[string]any{"flip": -1}, "flip"},
		{map[string]any{"width": 1000, "height": 1080}, "width"},
		{map[string]any{"width": 1920}, "width"},
		{map[string]any{"still_max_clients": 9}, "still_max_clients"},
		{map[string]any{"still_user": "a b"}, "still_user"},
		{map[string]any{"still_password": "short"}, "still_password"},
		{map[string]any{"still_password": "tab\there and long"}, "still_password"},
		{map[string]any{"led": 2}, "led"},
		{map[string]any{"rtsp": 2}, "rtsp"},
		{map[string]any{"rtsp_fps": 31}, "rtsp_fps"},
		{map[string]any{"rtsp_kbps": 249}, "rtsp_kbps"},
	} {
		code, out, _ := r.do(owner, "PUT", "/cameras/"+camID+"/settings", c.in)
		params, _ := out["params"].(map[string]any)
		if code != 400 || out["code"] != CodeBadSetting || params["key"] != c.key {
			t.Errorf("%v: %d %v", c.in, code, out)
		}
	}

	// Unknown or forbidden keys are refused, not dropped: settings replace
	// the whole set, so a dropped key would reset the camera to its card.
	for _, in := range []map[string]any{{"wifi_ssid": "x"}, {"pcl_url": "https://x"}, {"rtsp_port": 8554}, {"still_quality": 70, "qualty": 1}} {
		code, out, _ := r.do(owner, "PUT", "/cameras/"+camID+"/settings", in)
		if code != 400 || out["code"] != CodeBadRequest {
			t.Errorf("%v: %d %v", in, code, out)
		}
	}
	if code, _, _ := r.do(owner, "PATCH", "/cameras/"+camID, map[string]any{"name": "x", "extra": 1}); code != 400 {
		t.Errorf("rename with an unknown field: %d", code)
	}

	// A form post from another site is never read.
	req := httptest.NewRequest("PUT", "/cameras/"+camID+"/settings", strings.NewReader("still_quality=1"))
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	rec := httptest.NewRecorder()
	r.h.ServeHTTP(rec, req)
	if rec.Code != http.StatusUnsupportedMediaType && rec.Code != http.StatusForbidden && rec.Code != http.StatusNotFound {
		t.Errorf("form post: %d", rec.Code)
	}
}

func TestLogRequestAndUpload(t *testing.T) {
	r := newRig(t)
	r.pair()

	// Offline: no request.
	if code, out, _ := r.do(owner, "POST", "/cameras/"+camID+"/log", nil); code != 409 || out["code"] != CodeOffline {
		t.Fatalf("log offline: %d %v", code, out)
	}

	r.state(0, "")

	if code, out, _ := r.do(other, "POST", "/cameras/"+camID+"/log", nil); code != 403 || out["code"] != CodeNotYourPairing {
		t.Fatalf("ask log as other: %d %v", code, out)
	}

	if code, _, body := r.do(owner, "POST", "/cameras/"+camID+"/log", nil); code != 202 {
		t.Fatalf("ask log: %d %s", code, body)
	}

	req, _ := r.state(0, "")["log"].(string)
	if !strings.HasPrefix(req, "lg_") {
		t.Fatalf("no log request in state")
	}

	// A log nobody asked for, or for another request, is refused.
	if code, _ := r.device("/device/v1/log", map[string]any{"camera": camID, "key": camKey, "request": "lg_x", "boot": "x"}); code != 409 {
		t.Fatalf("unasked log: %d", code)
	}

	long := strings.Repeat("0123456789abcdef\n", 5000) // 85 000 bytes
	if code, out := r.device("/device/v1/log", map[string]any{"camera": camID, "key": camKey, "request": req,
		"boot": "boot ok\n", "camd": long}); code != 204 {
		t.Fatalf("log: %d %v", code, out)
	}

	_, out, _ := r.do(owner, "GET", "/cameras", nil)
	c := out["cameras"].([]any)[0].(map[string]any)
	l, _ := c["log"].(map[string]any)
	if l["boot"] != "boot ok\n" || len(l["camd"].(string)) > logMax || !strings.HasPrefix(l["camd"].(string), "0123") ||
		c["log_asked"] != false {
		t.Fatalf("log view: %v", c)
	}

	// Dropped after a day.
	r.now = r.now.Add(25 * time.Hour)
	_, out, _ = r.do(owner, "GET", "/cameras", nil)
	if out["cameras"].([]any)[0].(map[string]any)["log"] != nil {
		t.Fatalf("old log kept")
	}
}

func TestRestartOnlyByOwnerAndOnce(t *testing.T) {
	r := newRig(t)
	r.pair()
	r.state(0, "")

	if code, _, _ := r.do(other, "POST", "/cameras/"+camID+"/restart", map[string]any{"what": "camera"}); code != 403 {
		t.Fatalf("restart as other: %d", code)
	}

	if code, _, _ := r.do(owner, "POST", "/cameras/"+camID+"/restart", map[string]any{"what": "now"}); code != 400 {
		t.Fatalf("restart bad what: %d", code)
	}

	if code, _, _ := r.do(owner, "POST", "/cameras/"+camID+"/restart", map[string]any{"what": "camd"}); code != 202 {
		t.Fatalf("restart: %d", code)
	}

	if out := r.state(0, ""); out["restart"] != "camd" {
		t.Fatalf("restart not sent: %v", out)
	}

	if out := r.state(0, ""); out["restart"] != nil {
		t.Fatalf("restart sent twice: %v", out)
	}
}

func TestUnpairAndForget(t *testing.T) {
	r := newRig(t)
	r.pair()

	if code, _, _ := r.do(owner, "DELETE", "/cameras/"+camID, nil); code != 409 {
		t.Fatalf("forget paired: %d", code)
	}

	if code, _, _ := r.do(other, "DELETE", "/cameras/"+camID+"/pair", nil); code != 403 {
		t.Fatalf("unpair as other: %d", code)
	}

	if code, _, _ := r.do(owner, "DELETE", "/cameras/"+camID+"/pair", nil); code != 200 {
		t.Fatalf("unpair: %d", code)
	}

	if code, _, _ := r.do(owner, "DELETE", "/cameras/"+camID, nil); code != 204 {
		t.Fatalf("forget: %d", code)
	}

	if _, ok := r.store.m["camera/"+camID]; ok {
		t.Fatal("record kept")
	}
}

// BC-18: another person may not rename a camera someone else paired; a
// camera nobody pairs may be renamed by anyone who operates.
func TestRenameIsBoundToThePairer(t *testing.T) {
	r := newRig(t)
	r.pair()

	if code, out, _ := r.do(other, "PATCH", "/cameras/"+camID, map[string]any{"name": "Taken"}); code != 403 || out["code"] != CodeNotYourPairing {
		t.Fatalf("rename as other: %d %v", code, out)
	}

	if code, _, _ := r.do(owner, "PATCH", "/cameras/"+camID, map[string]any{"name": "Mine"}); code != 200 {
		t.Fatalf("rename as owner: %d", code)
	}

	if code, _, _ := r.do(owner, "DELETE", "/cameras/"+camID+"/pair", nil); code != 200 {
		t.Fatalf("unpair: %d", code)
	}

	if code, _, _ := r.do(other, "PATCH", "/cameras/"+camID, map[string]any{"name": "Free"}); code != 200 {
		t.Fatalf("rename unpaired as other: %d", code)
	}
}

// Page routes that change something refuse a request without a person.
func TestChangesNeedAPerson(t *testing.T) {
	r := newRig(t)
	r.pair()

	for _, c := range []struct{ method, path string }{
		{"PATCH", "/cameras/" + camID},
		{"DELETE", "/cameras/" + camID},
		{"PUT", "/cameras/" + camID + "/settings"},
		{"POST", "/cameras/" + camID + "/log"},
		{"POST", "/cameras/" + camID + "/restart"},
		{"POST", "/cameras/" + camID + "/pair"},
		{"DELETE", "/cameras/" + camID + "/pair"},
		{"PUT", "/cameras/" + camID + "/update"},
		{"DELETE", "/cameras/" + camID + "/update"},
	} {
		if code, out, _ := r.do("", c.method, c.path, map[string]any{"name": "x"}); code != 403 || out["code"] != CodePersonRequired {
			t.Errorf("%s %s without a person: %d %v", c.method, c.path, code, out)
		}
	}

	if _, ok := r.store.m["pair/"+camID]; !ok {
		t.Fatal("pairing lost")
	}
}

// BC-19: numbers at and past the edges of int32 and int64 are refused, on
// the page and from the camera.
func TestNumbersAtTheEdges(t *testing.T) {
	r := newRig(t)
	r.pair()

	edges := []string{"2147483648", "-2147483649", "9223372036854775807", "9223372036854775808", "-9223372036854775809", "1e30", "1.5"}
	for _, key := range []string{"still_quality", "flip", "still_max_clients", "still_min_interval_ms", "width", "ircut", "led", "rtsp", "rtsp_fps", "rtsp_kbps"} {
		for _, v := range edges {
			in := map[string]any{key: json.RawMessage(v)}
			if key == "width" {
				in["height"] = 1080
			}
			code, out, _ := r.do(owner, "PUT", "/cameras/"+camID+"/settings", in)
			if code != 400 {
				t.Errorf("%s=%s: %d %v", key, v, code, out)
			}
		}
	}

	for _, v := range []string{"9223372036854775808", "1e30", "1.5"} {
		code, _ := r.device("/device/v1/state", map[string]any{"camera": camID, "key": camKey, "settings_rev": json.RawMessage(v)})
		if code != 400 {
			t.Errorf("state settings_rev=%s: %d", v, code)
		}
	}
}

func TestStatusIsCleaned(t *testing.T) {
	s := cleanStatus(Status{Firmware: strings.Repeat("x", 41), IP: "<script>", FPS: -1, SettingsError: "\xff"})
	if s.Firmware != "?" || s.IP != "" || s.FPS != 0 || s.SettingsError != "?" {
		t.Fatalf("%+v", s)
	}
}

// deadStore answers nothing, as on a host without a record backend.
type deadStore struct{}

var errNoStore = errors.New("stateapi: wirerpc: -32601: this server serves no records")

func (deadStore) Get(context.Context, string) ([]byte, error)    { return nil, errNoStore }
func (deadStore) Put(context.Context, string, []byte) error      { return errNoStore }
func (deadStore) Delete(context.Context, string) error           { return errNoStore }
func (deadStore) List(context.Context, string) ([]string, error) { return nil, errNoStore }

func TestAFailingStoreIsNamed(t *testing.T) {
	r := newRig(t)
	r.svc = New(deadStore{}, func() time.Time { return r.now })
	r.h = r.svc.Handler()

	code, out, body := r.do(owner, "GET", "/cameras", nil)
	if code != 503 || out["code"] != CodeStoreUnavailable || strings.Contains(body, "wirerpc") {
		t.Fatalf("%d %s", code, body)
	}
}

func TestNothingStoredBeforePairing(t *testing.T) {
	r := newRig(t)

	hello := map[string]any{"camera": camID, "key": camKey, "pair_code": "482913", "firmware": "0.2.1", "ip": "192.168.1.20"}
	if code, _ := r.device("/device/v1/hello", hello); code != 403 {
		t.Fatalf("hello: %d", code)
	}

	if len(r.store.m) != 0 {
		t.Fatalf("stored before pairing: %v", r.store.m)
	}

	// The page lists it from memory, with the address for the picture link.
	_, _, body := r.do(owner, "GET", "/cameras", nil)
	if !strings.Contains(body, `"state":"pending"`) || !strings.Contains(body, `"address":"192.168.1.20"`) ||
		!strings.Contains(body, `"firmware":"0.2.1"`) || strings.Contains(body, "482913") {
		t.Fatalf("cameras: %s", body)
	}

	// Not an address: dropped.
	hello["ip"] = "http://evil.example/"
	r.device("/device/v1/hello", hello)
	if _, _, body = r.do(owner, "GET", "/cameras", nil); strings.Contains(body, "evil") {
		t.Fatalf("address kept: %s", body)
	}

	// Forgetting it drops the request; the record comes only with pairing.
	if code, _, _ := r.do(owner, "DELETE", "/cameras/"+camID, nil); code != 204 {
		t.Fatalf("forget pending: %d", code)
	}

	r.pair()

	if _, ok := r.store.m["camera/"+camID]; !ok {
		t.Fatal("no record after pairing")
	}
}

func TestPendingCamerasAreBounded(t *testing.T) {
	r := newRig(t)

	hello := func(i int) int {
		id := fmt.Sprintf("cam_%012x", i)
		code, _ := r.device("/device/v1/hello", map[string]any{"camera": id, "key": camKey, "pair_code": "123456"})

		return code
	}

	for i := 0; i < maxPending; i++ {
		if code := hello(i); code != 403 {
			t.Fatalf("camera %d: %d", i, code)
		}
	}

	if code := hello(maxPending); code != 429 {
		t.Fatalf("over the limit: %d", code)
	}

	// One that asks already may ask again.
	if code := hello(0); code != 403 {
		t.Fatalf("again: %d", code)
	}

	// Ten minutes later the requests are gone and there is room again.
	r.now = r.now.Add(11 * time.Minute)
	if code := hello(maxPending); code != 403 {
		t.Fatalf("after expiry: %d", code)
	}
}

func TestDeviceBodiesMayCarryMore(t *testing.T) {
	r := newRig(t)
	r.pair()

	// A newer firmware may send fields this module does not know.
	body := map[string]any{"camera": camID, "key": camKey, "settings_rev": 0, "future": true,
		"status": map[string]any{"firmware": "9.9.9", "uptime_s": 1, "fps": 30, "new_field": "x"}}
	if code, out := r.device("/device/v1/state", body); code != 200 {
		t.Fatalf("state with more fields: %d %v", code, out)
	}
}

func (r *rig) camera(who string) map[string]any {
	r.t.Helper()

	_, out, body := r.do(who, "GET", "/cameras", nil)

	list, _ := out["cameras"].([]any)
	if len(list) != 1 {
		r.t.Fatalf("cameras as %s: %s", who, body)
	}

	return list[0].(map[string]any)
}

// pairAs pairs camID with another key, by another person.
func (r *rig) pairAs(who, key string) {
	r.t.Helper()

	r.device("/device/v1/hello", map[string]any{"camera": camID, "key": key, "pair_code": "135790", "ip": "192.168.1.21"})

	if code, _, body := r.do(who, "POST", "/cameras/"+camID+"/pair", map[string]any{"code": "135790"}); code != 200 {
		r.t.Fatalf("pair as %s: %d %s", who, code, body)
	}
}

// BC-29: a picture password the camera never took, and the logs, end with
// the pairing. The next key paired under the same id gets neither.
func TestUnpairingLeavesNothingForTheNextKey(t *testing.T) {
	r := newRig(t)
	r.pair()
	r.state(0, "")
	r.do(owner, "POST", "/cameras/"+camID+"/log", nil)

	req, _ := r.state(0, "")["log"].(string)
	if code, out := r.device("/device/v1/log", map[string]any{"camera": camID, "key": camKey, "request": req, "boot": "b", "camd": "c"}); code != 204 {
		t.Fatalf("log: %d %v", code, out)
	}

	if code, _, body := r.do(owner, "PUT", "/cameras/"+camID+"/settings", map[string]any{"flip": 3, "still_password": goodPw}); code != 200 {
		t.Fatalf("settings: %d %s", code, body)
	}

	r.do(owner, "POST", "/cameras/"+camID+"/restart", map[string]any{"what": "camera"})

	if code, _, _ := r.do(owner, "DELETE", "/cameras/"+camID+"/pair", nil); code != 200 {
		t.Fatalf("unpair: %d", code)
	}

	for k, v := range r.store.m {
		if strings.Contains(string(v), goodPw) || k == "log/"+camID {
			t.Fatalf("left after unpairing: %s %s", k, v)
		}
	}

	key := strings.Repeat("c3", 32)
	r.pairAs(other, key)

	code, out := r.device("/device/v1/hello", map[string]any{"camera": camID, "key": key})
	if s, _ := out["settings"].(map[string]any); code != 200 || s["flip"] != 3.0 || s["still_password"] != nil {
		t.Fatalf("hello of the next key: %d %v", code, out)
	}

	code, out = r.device("/device/v1/state", map[string]any{"camera": camID, "key": key, "status": map[string]any{}})
	if s, _ := out["settings"].(map[string]any); code != 200 || s["still_password"] != nil || out["restart"] != nil || out["log"] != nil {
		t.Fatalf("state of the next key: %d %v", code, out)
	}
}

// A record 0.4.0 left behind still holds the password; pairing drops it.
func TestPairingDropsAPasswordLeftBefore(t *testing.T) {
	r := newRig(t)
	r.store.m["camera/"+camID] = []byte(`{"id":"` + camID + `","name":"Old","settings_rev":4,"pending_password":"` + goodPw + `"}`)

	var rec Record
	if json.Unmarshal(r.store.m["camera/"+camID], &rec) != nil || rec.PendingPassword != goodPw {
		t.Fatal("the test record does not match Record")
	}

	r.pair()

	if out := r.state(0, ""); out["settings_rev"] != 4.0 || strings.Contains(fmt.Sprint(out), goodPw) {
		t.Fatalf("state: %v", out)
	}
}

// BC-30: the address of an unpaired camera becomes a link, so only private
// ones are taken. The camera can ask to be paired all the same.
func TestOnlyPrivateAddressesBecomeALink(t *testing.T) {
	for ip, want := range map[string]any{
		"192.168.1.20": "192.168.1.20", "10.1.2.3": "10.1.2.3", "172.16.0.1": "172.16.0.1", "172.31.255.254": "172.31.255.254",
		"172.15.0.1": nil, "172.32.0.1": nil, "203.0.113.9": nil, "8.8.8.8": nil, "127.0.0.1": nil, "169.254.169.254": nil,
		"0.0.0.0": nil, "192.168.1.999": nil, "192.168.01.2": nil, "::ffff:192.168.1.2": nil, "fd00::1": nil,
		"192.168.1.20@example.org": nil, "": nil,
	} {
		r := newRig(t)

		if code, _ := r.device("/device/v1/hello", map[string]any{"camera": camID, "key": camKey, "pair_code": "482913", "ip": ip}); code != 403 {
			t.Fatalf("hello with %q: %d", ip, code)
		}

		if c := r.camera(owner); c["address"] != want {
			t.Errorf("address for %q: %v", ip, c["address"])
		}
	}
}

// BC-31: address, settings and logs only for the person who paired it.
func TestOthersDoNotSeeAddressSettingsAndLogs(t *testing.T) {
	r := newRig(t)
	r.pair()
	r.do(owner, "PUT", "/cameras/"+camID+"/settings", map[string]any{"still_user": "doorwatch", "still_password": goodPw})
	r.state(0, "")
	r.do(owner, "POST", "/cameras/"+camID+"/log", nil)

	req, _ := r.state(0, "")["log"].(string)
	r.device("/device/v1/log", map[string]any{"camera": camID, "key": camKey, "request": req, "boot": "bootline", "camd": "camdline"})

	private := []string{"192.168.1.20", "doorwatch", "bootline", "camdline", `"password_pending":true`}

	_, _, body := r.do(owner, "GET", "/cameras", nil)
	for _, v := range private {
		if !strings.Contains(body, v) {
			t.Errorf("the pairer does not see %s: %s", v, body)
		}
	}

	for _, who := range []string{other, ""} {
		_, _, body = r.do(who, "GET", "/cameras", nil)
		for _, v := range private {
			if strings.Contains(body, v) {
				t.Errorf("%q sees %s", who, v)
			}
		}

		if !strings.Contains(body, `"online":true`) {
			t.Errorf("%q does not see the status: %s", who, body)
		}
	}

	// Unpaired it belongs to nobody, so nobody sees them.
	r.do(owner, "DELETE", "/cameras/"+camID+"/pair", nil)

	_, _, body = r.do(owner, "GET", "/cameras", nil)
	for _, v := range private {
		if strings.Contains(body, v) {
			t.Errorf("unpaired, still seen: %s", v)
		}
	}
}
