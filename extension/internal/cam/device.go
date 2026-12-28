package cam

import (
	"context"
	"net/http"
	"net/netip"
	"regexp"
	"strings"
	"time"
	"unicode/utf8"
)

type helloIn struct {
	Camera      string `json:"camera"`
	Key         string `json:"key"`
	PairCode    string `json:"pair_code"`
	Firmware    string `json:"firmware"`
	IP          string `json:"ip"` // its own address, for the page's link to the picture
	SettingsRev int    `json:"settings_rev"`
}

type helloOut struct {
	Camera      string         `json:"camera"`
	Name        string         `json:"name"`
	SettingsRev int            `json:"settings_rev"`
	Settings    map[string]any `json:"settings,omitempty"`
	ServerTime  time.Time      `json:"server_time"`
}

func cleanFirmware(v string) string {
	if v == "" || len(v) > 40 || !utf8.ValidString(v) {
		return "?"
	}

	return v
}

func (s *Service) hello(w http.ResponseWriter, r *http.Request) {
	var in helloIn
	if !decode(w, r, &in) {
		return
	}

	if !validCamera(in.Camera) || !cameraKey.MatchString(in.Key) {
		badRequest(w, "camera must be cam_ and 12 hex digits, key 64 lower-case hex digits")

		return
	}

	if p, paired := s.pairing(r.Context(), in.Camera); paired {
		if !keyMatches(p, in.Key) {
			problem(w, http.StatusForbidden, CodeKeyRefused, "The camera key is not the paired one",
				"Unpair the camera on the page and pair it again.", nil)

			return
		}
	} else {
		if !pairCode.MatchString(in.PairCode) {
			badRequest(w, "pair_code must be 6 digits while the camera is not paired")

			return
		}

		fresh, ok := s.offerPairing(in.Camera, in.Key, in.PairCode, in.Firmware, privateIPv4(in.IP))
		if !ok {
			problem(w, http.StatusTooManyRequests, CodeTooManyUnpaired, "Too many cameras are asking to be paired",
				"Pair or forget one on the page, or wait ten minutes.", nil)

			return
		}

		problem(w, http.StatusForbidden, CodePairingRequired, "The camera is not paired",
			"Enter the code in the camera's picture on the page.", map[string]any{"new_code": !fresh})

		return
	}

	rec, err := s.noteCamera(r.Context(), in.Camera, in.Firmware)
	if err != nil {
		storeFailed(w, "The camera could not be stored")

		return
	}

	out := helloOut{Camera: rec.ID, Name: rec.Name, SettingsRev: rec.SettingsRev, ServerTime: s.now().UTC()}
	if in.SettingsRev != rec.SettingsRev {
		out.Settings = forCamera(rec)
	}

	answer(w, http.StatusOK, out)
}

// noteCamera keeps a record of a camera, made on first contact, with its
// firmware and the time it was seen.
func (s *Service) noteCamera(ctx context.Context, id, firmware string) (Record, error) {
	now := s.now().UTC()

	rec, err := s.record(ctx, id)
	if err != nil {
		rec = Record{ID: id, Name: "Camera " + id[len(id)-4:], FirstSeen: now}
	}

	rec.Firmware, rec.LastSeen = cleanFirmware(firmware), now

	return rec, s.putJSON(ctx, "camera/"+id, rec)
}

type stateIn struct {
	Camera      string `json:"camera"`
	Key         string `json:"key"`
	SettingsRev int    `json:"settings_rev"`
	Status      Status `json:"status"`
}

type stateOut struct {
	SettingsRev int            `json:"settings_rev"`
	Settings    map[string]any `json:"settings,omitempty"`
	Log         string         `json:"log,omitempty"`
	Restart     string         `json:"restart,omitempty"`
	Update      map[string]any `json:"update,omitempty"`
}

var ipv4 = regexp.MustCompile(`^[0-9]{1,3}(\.[0-9]{1,3}){3}$`)

// privateIPv4 returns the address when it is a private one (RFC 1918), else
// "". Anyone who reaches the server can send a hello, and the page makes a
// link of the address where a person enters the picture password, so it must
// not lead out of the local network.
func privateIPv4(v string) string {
	a, err := netip.ParseAddr(v)
	if err != nil || !a.Is4() || !a.IsPrivate() {
		return ""
	}

	return a.String()
}

// cleanStatus keeps a camera's report within the shapes the page draws.
func cleanStatus(in Status) Status {
	in.Firmware = cleanFirmware(in.Firmware)
	if !ipv4.MatchString(in.IP) {
		in.IP = ""
	}

	if len(in.SettingsError) > 200 || !utf8.ValidString(in.SettingsError) {
		in.SettingsError = "?"
	}

	if in.FPS < 0 || in.FPS > 1000 {
		in.FPS = 0
	}

	return in
}

func (s *Service) state(w http.ResponseWriter, r *http.Request) {
	var in stateIn
	if !decode(w, r, &in) {
		return
	}

	if !s.authCamera(w, r, in.Camera, in.Key) {
		return
	}

	rec, err := s.record(r.Context(), in.Camera)
	if err != nil {
		storeFailed(w, "The camera could not be read")

		return
	}

	now := s.now().UTC()
	changed := false

	// The camera runs the revision that carried the new password: drop it.
	if rec.PendingPassword != "" && in.SettingsRev == rec.SettingsRev && in.Status.SettingsError == "" {
		rec.PendingPassword = ""
		at := now
		rec.PasswordSetAt = &at
		changed = true
	}

	if now.Sub(rec.LastSeen) > time.Minute || rec.Firmware != cleanFirmware(in.Status.Firmware) {
		rec.LastSeen, rec.Firmware = now, cleanFirmware(in.Status.Firmware)
		changed = true
	}

	if changed {
		if err := s.putJSON(r.Context(), "camera/"+rec.ID, rec); err != nil {
			storeFailed(w, "The camera could not be stored")

			return
		}
	}

	out := stateOut{SettingsRev: rec.SettingsRev}
	if in.SettingsRev != rec.SettingsRev {
		out.Settings = forCamera(rec)
	}

	s.mu.Lock()
	s.live[rec.ID] = &Live{Status: cleanStatus(in.Status), SettingsRev: in.SettingsRev, SeenAt: now}
	if id, ok := s.logAsked[rec.ID]; ok {
		out.Log = id
	}

	if what, ok := s.restart[rec.ID]; ok {
		out.Restart = what
		delete(s.restart, rec.ID)
	}
	s.mu.Unlock()

	out.Update = s.updateFor(r.Context(), rec.ID, cleanFirmware(in.Status.Firmware))

	answer(w, http.StatusOK, out)
}

type logIn struct {
	Camera  string `json:"camera"`
	Key     string `json:"key"`
	Request string `json:"request"`
	Boot    string `json:"boot"`
	Camd    string `json:"camd"`
}

// tail keeps the last max bytes of a log, from the start of a line, as
// valid UTF-8.
func tail(v string, maxBytes int) string {
	if len(v) > maxBytes {
		v = v[len(v)-maxBytes:]
		if i := strings.IndexByte(v, '\n'); i >= 0 {
			v = v[i+1:]
		}
	}

	return strings.ToValidUTF8(v, "\uFFFD")
}

func (s *Service) deviceLog(w http.ResponseWriter, r *http.Request) {
	var in logIn
	if !decode(w, r, &in) {
		return
	}

	if !s.authCamera(w, r, in.Camera, in.Key) {
		return
	}

	s.mu.Lock()
	asked, ok := s.logAsked[in.Camera]
	if ok && asked == in.Request {
		delete(s.logAsked, in.Camera)
	}
	s.mu.Unlock()

	// Only logs that were asked for are kept.
	if !ok || asked != in.Request {
		problem(w, http.StatusConflict, CodeBadRequest, "No log was asked for with this request", "", nil)

		return
	}

	up := LogUpload{At: s.now().UTC(), Boot: tail(in.Boot, logMax), Camd: tail(in.Camd, logMax)}
	if err := s.putJSON(r.Context(), "log/"+in.Camera, up); err != nil {
		storeFailed(w, "The log could not be stored")

		return
	}

	w.WriteHeader(http.StatusNoContent)
}
