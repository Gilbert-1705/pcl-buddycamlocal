// Package cam serves the cameras' device API and the page's API: pairing,
// live status, settings, log requests and restarts. The camera always asks;
// the module never connects to a camera (docs/device-api.md).
package cam

import (
	"context"
	"crypto/ecdsa"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"net/http"
	"regexp"
	"sync"
	"time"

	"github.com/prusa3d/prusa-connect/sdk/routesapi"
)

// Store is the key/value store the host keeps for the module. Keys are
// "camera/<id>", "pair/<id>" and "log/<id>".
type Store interface {
	Get(ctx context.Context, key string) ([]byte, error)
	Put(ctx context.Context, key string, value []byte) error
	Delete(ctx context.Context, key string) error
	List(ctx context.Context, prefix string) ([]string, error)
}

// ErrNoRecord is what a Store returns for a missing key.
var ErrNoRecord = errors.New("cam: no record")

// Record is what the module keeps about a camera.
type Record struct {
	ID        string    `json:"id"`
	Name      string    `json:"name"`
	Firmware  string    `json:"firmware"`
	FirstSeen time.Time `json:"first_seen"`
	LastSeen  time.Time `json:"last_seen"`

	// SettingsRev counts the changes made on the page. The camera reports
	// the revision it runs; while they differ, the settings go out again.
	SettingsRev int      `json:"settings_rev"`
	Settings    Settings `json:"settings"`
	// PendingPassword is a new picture password on its way to the camera.
	// It is dropped as soon as the camera runs the revision that carries
	// it; then only PasswordSetAt is kept.
	PendingPassword string     `json:"pending_password,omitempty"`
	PasswordSetAt   *time.Time `json:"password_set_at,omitempty"`
}

// Status is what a camera reports in every state call.
type Status struct {
	Firmware       string  `json:"firmware"`
	UptimeS        int64   `json:"uptime_s"`
	FPS            float64 `json:"fps"`
	MemAvailableKB int64   `json:"mem_available_kb"`
	RSSIdBm        int     `json:"rssi_dbm"`
	IP             string  `json:"ip"`
	Pictures       int64   `json:"pictures"`
	Width          int     `json:"width"`
	Height         int     `json:"height"`
	SettingsError  string  `json:"settings_error"`
}

// Live is the latest state a camera posted, kept in memory.
type Live struct {
	Status
	SettingsRev int       `json:"settings_rev"`
	SeenAt      time.Time `json:"seen_at"`
	Online      bool      `json:"online"`
}

// LogUpload is the last set of logs a camera sent.
type LogUpload struct {
	At   time.Time `json:"at"`
	Boot string    `json:"boot"`
	Camd string    `json:"camd"`
}

// Service is the module's logic. Its zero value is not usable; call New.
type Service struct {
	store Store
	now   func() time.Time

	mu       sync.Mutex
	live     map[string]*Live
	pendings map[string]*pending
	lockouts map[string]lockout
	logAsked map[string]string // camera -> request id
	restart  map[string]string // camera -> "camd" or "camera"

	dataDir   string           // the data directory the operator granted, or ""
	updateKey *ecdsa.PublicKey // from the option update_public_key, nil for none
}

// New builds a service.
func New(store Store, now func() time.Time) *Service {
	if now == nil {
		now = time.Now
	}

	return &Service{
		store:    store,
		now:      now,
		live:     map[string]*Live{},
		pendings: map[string]*pending{},
		lockouts: map[string]lockout{},
		logAsked: map[string]string{},
		restart:  map[string]string{},
	}
}

const (
	// onlineFor: a camera counts as online this long after its last state
	// (it posts every 10 s).
	onlineFor = 30 * time.Second
	// logKeepFor: an uploaded log is dropped after a day.
	logKeepFor = 24 * time.Hour
	// logMax is the most of each log the module keeps.
	logMax = 64 << 10
)

var cameraID = regexp.MustCompile(`^cam_[0-9a-f]{12}$`)

func validCamera(id string) bool { return cameraID.MatchString(id) }

func token(prefix string) string {
	var b [12]byte

	_, _ = rand.Read(b[:])

	return prefix + hex.EncodeToString(b[:])
}

func (s *Service) record(ctx context.Context, id string) (Record, error) {
	var rec Record

	if !validCamera(id) {
		return rec, ErrNoRecord
	}

	raw, err := s.store.Get(ctx, "camera/"+id)
	if err != nil {
		return rec, err
	}

	err = json.Unmarshal(raw, &rec)

	return rec, err
}

func (s *Service) putJSON(ctx context.Context, key string, v any) error {
	raw, err := json.Marshal(v)
	if err != nil {
		return err
	}

	return s.store.Put(ctx, key, raw)
}

// Handler serves both APIs. Paths are relative to the module mount.
func (s *Service) Handler() http.Handler {
	mux := http.NewServeMux()

	mux.HandleFunc("POST /device/v1/hello", s.hello)
	mux.HandleFunc("POST /device/v1/state", s.state)
	mux.HandleFunc("POST /device/v1/log", s.deviceLog)
	mux.HandleFunc("POST /device/v1/update/chunk", s.deviceUpdateChunk)
	mux.HandleFunc("POST /device/v1/update/result", s.deviceUpdateResult)

	mux.HandleFunc("GET /cameras", s.pageCameras)
	// Every page route that changes something needs a person: the host
	// passes one for a signed-in operator, and decisions below are bound to
	// it (docs/security-notes.md, "Who may do what").
	mux.HandleFunc("PATCH /cameras/{id}", personal(s.pageRename))
	mux.HandleFunc("DELETE /cameras/{id}", personal(s.pageForget))
	mux.HandleFunc("PUT /cameras/{id}/settings", personal(s.pageSettings))
	mux.HandleFunc("POST /cameras/{id}/log", personal(s.pageAskLog))
	mux.HandleFunc("POST /cameras/{id}/restart", personal(s.pageRestart))
	mux.HandleFunc("POST /cameras/{id}/pair", personal(s.pagePair))
	mux.HandleFunc("DELETE /cameras/{id}/pair", personal(s.pageUnpair))
	mux.HandleFunc(UpdateUploadMethod+" "+UpdateUploadPath, personal(s.pageUploadUpdate))
	mux.HandleFunc("DELETE /cameras/{id}/update", personal(s.pageWithdrawUpdate))

	return guard(mux)
}

// guard adds the headers every answer carries.
func guard(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("X-Content-Type-Options", "nosniff")
		w.Header().Set("Cache-Control", "no-store")
		next.ServeHTTP(w, r)
	})
}

// personal refuses a page request that carries no person.
func personal(h http.HandlerFunc) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if routesapi.PrincipalOf(r) == "" {
			problem(w, http.StatusForbidden, CodePersonRequired, "Only a signed-in person may do this", "", nil)

			return
		}

		h(w, r)
	}
}
