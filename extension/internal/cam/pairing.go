package cam

import (
	"context"
	"crypto/sha256"
	"crypto/subtle"
	"encoding/hex"
	"encoding/json"
	"errors"
	"net/http"
	"regexp"
	"time"

	"github.com/prusa3d/prusa-connect/sdk/routesapi"
)

// Pairing binds a camera to a key only it holds, as in pcl-spool-camera.
// The camera makes a random 32-byte key once and sends it in the body of
// every request. The module keeps only the key's SHA-256, under "pair/<id>".
//
// A camera without a stored pairing draws a 6-digit code it made itself into
// its pictures and sends it with its key in hello. A person enters that code
// on the page; only then is the key's hash stored. So a camera is paired only
// by someone who can see its picture, and nobody without the key can speak
// for it after.
//
// The key travels inside the request body because a module only gets the
// default request headers (routesapi.GrantedRequestHeaders); the body is
// protected by TLS.

// Pairing is the stored pairing of a camera.
type Pairing struct {
	KeyHash  string    `json:"key_hash"`
	PairedAt time.Time `json:"paired_at"`
	PairedBy string    `json:"paired_by"`
}

// PairingView is a camera's pairing as the page sees it. It never holds the
// key or its hash.
type PairingView struct {
	State          string     `json:"state"` // "paired", "pending" or "none"
	PairedAt       *time.Time `json:"paired_at,omitempty"`
	PairedByYou    bool       `json:"paired_by_you,omitempty"`
	PendingExpires *time.Time `json:"pending_expires,omitempty"`
}

type pending struct {
	keyHash  [32]byte
	code     string
	expires  time.Time
	attempts int

	// What the camera said about itself, for the page. Nothing of a camera
	// that is not paired is stored: its requests need no credential.
	firmware  string
	address   string
	firstSeen time.Time
	lastSeen  time.Time
}

// lockout is a camera whose code was guessed wrong too often: no pairing
// until the time, and the code that was guessed at is not taken again.
type lockout struct {
	until time.Time
	code  string
}

const (
	pairFor = 10 * time.Minute
	// maxPending bounds the cameras asking to be paired at one time. The
	// requests need no credential, so anyone who reaches the server could
	// ask; more cameras than this have to wait until one is paired, dropped
	// or gone for ten minutes.
	maxPending   = 8
	pairAttempts = 5
	pairLockFor  = 10 * time.Minute
)

var (
	cameraKey = regexp.MustCompile(`^[0-9a-f]{64}$`)
	pairCode  = regexp.MustCompile(`^[0-9]{6}$`)
)

func keyHash(key string) [32]byte { return sha256.Sum256([]byte(key)) }

func (s *Service) pairing(ctx context.Context, id string) (Pairing, bool) {
	var p Pairing

	raw, err := s.store.Get(ctx, "pair/"+id)
	if err != nil || json.Unmarshal(raw, &p) != nil || p.KeyHash == "" {
		return Pairing{}, false
	}

	return p, true
}

// keyMatches compares a camera's key with a stored hash in constant time.
func keyMatches(p Pairing, key string) bool {
	want, err := hex.DecodeString(p.KeyHash)
	if err != nil || len(want) != sha256.Size || !cameraKey.MatchString(key) {
		return false
	}

	got := keyHash(key)

	return subtle.ConstantTimeCompare(want, got[:]) == 1
}

// authCamera checks that a request speaks for a paired camera with its
// key. It answers the problem itself and reports false when not.
func (s *Service) authCamera(w http.ResponseWriter, r *http.Request, id, key string) bool {
	if !validCamera(id) {
		badRequest(w, "camera must be cam_ and 12 hex digits")

		return false
	}

	p, paired := s.pairing(r.Context(), id)
	if !paired {
		problem(w, http.StatusForbidden, CodePairingRequired, "The camera is not paired",
			"Say hello with a pairing code and enter it on the page.", nil)

		return false
	}

	if !keyMatches(p, key) {
		problem(w, http.StatusForbidden, CodeKeyRefused, "The camera key is not the paired one",
			"Unpair the camera on the page and pair it again.", nil)

		return false
	}

	return true
}

// offerPairing keeps a camera's pairing request until the page confirms it.
// A newer request for the same camera replaces an older one, but keeps the
// count of wrong codes when the code is the same. fresh is false when the
// code was guessed at too often: the camera must show a new one. ok is false
// when maxPending other cameras are asking already.
func (s *Service) offerPairing(id, key, code, firmware, address string) (fresh, ok bool) {
	s.mu.Lock()
	defer s.mu.Unlock()

	s.dropExpiredPairings()

	if l, locked := s.lockouts[id]; locked && l.code == code {
		return false, true
	}

	now := s.now()
	old, known := s.pendings[id]

	if !known && len(s.pendings) >= maxPending {
		return true, false
	}

	attempts, first := 0, now
	if known {
		first = old.firstSeen
		if old.code == code {
			attempts = old.attempts
		}
	}

	s.pendings[id] = &pending{
		keyHash: keyHash(key), code: code, expires: now.Add(pairFor), attempts: attempts,
		firmware: cleanFirmware(firmware), address: address, firstSeen: first, lastSeen: now,
	}

	return true, true
}

// dropExpiredPairings forgets old requests and ended lockouts. Hold s.mu.
func (s *Service) dropExpiredPairings() {
	now := s.now()
	for id, p := range s.pendings {
		if now.After(p.expires) {
			delete(s.pendings, id)
		}
	}

	for id, l := range s.lockouts {
		if now.After(l.until) {
			delete(s.lockouts, id)
		}
	}
}

func (s *Service) pairingView(ctx context.Context, id, principal string) PairingView {
	if p, ok := s.pairing(ctx, id); ok {
		at := p.PairedAt

		return PairingView{State: "paired", PairedAt: &at, PairedByYou: p.PairedBy != "" && p.PairedBy == principal}
	}

	s.mu.Lock()
	defer s.mu.Unlock()

	if p, ok := s.pendings[id]; ok && !s.now().After(p.expires) {
		exp := p.expires

		return PairingView{State: "pending", PendingExpires: &exp}
	}

	return PairingView{State: "none"}
}

type pairIn struct {
	Code string `json:"code"`
}

// pagePair confirms a camera's pairing request with the code its screen
// shows. Five wrong codes drop the request and block pairing that camera for
// ten minutes; the camera must then show a new code.
func (s *Service) pagePair(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")
	if !validCamera(id) {
		problem(w, http.StatusNotFound, CodeUnknownCamera, "No such camera", id, nil)

		return
	}

	var in pairIn
	if !decodePage(w, r, &in) {
		return
	}

	if _, paired := s.pairing(r.Context(), id); paired {
		problem(w, http.StatusConflict, CodeAlreadyPaired, "The camera is paired already",
			"Unpair it first to pair it again.", nil)

		return
	}

	s.mu.Lock()
	s.dropExpiredPairings()

	if _, locked := s.lockouts[id]; locked {
		s.mu.Unlock()
		problem(w, http.StatusTooManyRequests, CodePairingLocked, "Too many wrong codes",
			"Pairing this camera is blocked for ten minutes; it will show a new code.", nil)

		return
	}

	p, ok := s.pendings[id]
	if !ok {
		s.mu.Unlock()
		problem(w, http.StatusNotFound, CodeNoPairing, "The camera is not asking to be paired",
			"Open the camera; it shows a code while it waits.", nil)

		return
	}

	if !pairCode.MatchString(in.Code) || subtle.ConstantTimeCompare([]byte(in.Code), []byte(p.code)) != 1 {
		p.attempts++
		if p.attempts >= pairAttempts {
			delete(s.pendings, id)
			s.lockouts[id] = lockout{until: s.now().Add(pairLockFor), code: p.code}
		}
		s.mu.Unlock()
		problem(w, http.StatusBadRequest, CodeWrongPairingCode, "The code is not the one on the camera", "", nil)

		return
	}

	hash, firmware := p.keyHash, p.firmware
	delete(s.pendings, id)
	s.mu.Unlock()

	// Whatever an earlier pairing left goes first: this key may belong to
	// another camera or another person.
	if err := s.dropLeftovers(r.Context(), id); err != nil {
		storeFailed(w, "What an earlier pairing left could not be removed")

		return
	}

	// The camera gets its record now, made by a signed-in person.
	if _, err := s.noteCamera(r.Context(), id, firmware); err != nil {
		storeFailed(w, "The camera could not be stored")

		return
	}

	rec := Pairing{KeyHash: hex.EncodeToString(hash[:]), PairedAt: s.now().UTC(), PairedBy: routesapi.PrincipalOf(r)}
	if err := s.putJSON(r.Context(), "pair/"+id, rec); err != nil {
		storeFailed(w, "The pairing could not be stored")

		return
	}

	answer(w, http.StatusOK, s.pairingView(r.Context(), id, routesapi.PrincipalOf(r)))
}

// dropLeftovers removes what one pairing must not hand to the next: a
// picture password the camera never took, the logs, an update on offer and
// everything asked of the camera. Unpairing calls it, and pairing again:
// that covers records of versions that did not (up to 0.4.0) and a request
// of the old camera that was under way while it was unpaired.
func (s *Service) dropLeftovers(ctx context.Context, id string) error {
	rec, err := s.record(ctx, id)
	if err != nil && !errors.Is(err, ErrNoRecord) {
		return err
	}

	if err == nil && rec.PendingPassword != "" {
		rec.PendingPassword = ""
		if err := s.putJSON(ctx, "camera/"+id, rec); err != nil {
			return err
		}
	}

	for _, k := range []string{"log/", "upoffer/"} {
		if err := s.store.Delete(ctx, k+id); err != nil && !errors.Is(err, ErrNoRecord) {
			return err
		}
	}

	s.mu.Lock()
	delete(s.live, id)
	delete(s.logAsked, id)
	delete(s.restart, id)
	s.mu.Unlock()

	return nil
}

// pageUnpair removes a camera's pairing. Only the person who paired it may;
// a pairing stored without a person may be removed by anyone who operates
// the module.
func (s *Service) pageUnpair(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")

	p, ok := s.pairing(r.Context(), id)
	if !ok {
		problem(w, http.StatusNotFound, CodeNoPairing, "The camera is not paired", id, nil)

		return
	}

	// A pairing stored without a person (none is made that way since the
	// page routes need one) may be released by anyone who may operate.
	if p.PairedBy != "" && p.PairedBy != routesapi.PrincipalOf(r) {
		problem(w, http.StatusForbidden, CodeNotYourPairing, "Only the person who paired the camera can unpair it", "", nil)

		return
	}

	// Before the pairing goes: if this fails, the camera stays paired and
	// unpairing can be tried again.
	if err := s.dropLeftovers(r.Context(), id); err != nil {
		storeFailed(w, "What the pairing kept could not be removed")

		return
	}

	if err := s.store.Delete(r.Context(), "pair/"+id); err != nil {
		storeFailed(w, "The pairing could not be removed")

		return
	}

	answer(w, http.StatusOK, s.pairingView(r.Context(), id, routesapi.PrincipalOf(r)))
}
