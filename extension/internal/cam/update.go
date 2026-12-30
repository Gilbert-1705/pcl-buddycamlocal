package cam

import (
	"bufio"
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/sha256"
	"crypto/sha512"
	"crypto/x509"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"encoding/pem"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"time"
	"unicode"

	"github.com/prusa3d/prusa-connect/sdk/routesapi"
)

// Updates of the camera's files on its card. A person uploads a signed
// package on the page for a camera they paired; the module checks it, keeps
// it in its data directory and offers it in the answer to state. The camera
// fetches it in chunks, checks the signature itself with buddycam/update.pub,
// applies it and reports the result (docs/updates.md).
//
// The upload is one file, made by the release workflow
// (firmware/scripts/make-update.py):
//
//	BCLUP1\n
//	{"version":"0.3.0","size":123456,"sha256":"<hex>","signature":"<base64 DER>"}\n
//	<size bytes of payload>
//
// The payload is a list of files, each "<name> <size>\n<bytes>", with names
// from updateFiles only. The signature is ECDSA P-384 with SHA-384 over
// UpdateMessage.

const (
	updateMagic     = "BCLUP1\n"
	maxHeaderBytes  = 1024
	maxPayloadBytes = 2 << 20
	updateChunk     = 64 << 10 // the camera has little memory
	maxReasonRunes  = 120
)

// The staged route of the upload, as module.yaml names it.
const (
	UpdateUploadMethod = http.MethodPut
	UpdateUploadPath   = "/cameras/{id}/update"
)

// updateFiles are the files a package may carry, and how each must start.
// How the start script begins is checked where it matters: by
// firmware/scripts/make-update.sh before signing and by the camera before it
// installs (firmware/src/update_parse.c).
var updateFiles = map[string][]byte{
	"camd":      {0x7f, 'E', 'L', 'F', 1, 1}, // 32-bit little-endian ELF
	"lp_app.sh": nil,
	"VERSION":   nil,
}

var versionPattern = regexp.MustCompile(`^[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}$`)

// UpdateMessage is what the signature covers: the version, the size and the
// SHA-256 of the payload, so a signed package cannot be offered under
// another version.
func UpdateMessage(version string, size int64, sum string) []byte {
	return fmt.Appendf(nil, "pcl-buddycamlocal update v1\nversion=%s\nsize=%d\nsha256=%s\n", version, size, sum)
}

// ParseUpdateKey reads the option update_public_key: a PEM block or the
// base64 of a DER SubjectPublicKeyInfo, of an ECDSA P-384 key. Empty is no
// key (updates off).
func ParseUpdateKey(s string) (*ecdsa.PublicKey, error) {
	s = strings.TrimSpace(s)
	if s == "" {
		return nil, nil //nolint:nilnil // no key configured is not an error.
	}

	var der []byte

	if block, _ := pem.Decode([]byte(s)); block != nil {
		der = block.Bytes
	} else {
		raw, err := base64.StdEncoding.DecodeString(strings.Join(strings.Fields(s), ""))
		if err != nil {
			return nil, errors.New("update_public_key is neither PEM nor base64")
		}

		der = raw
	}

	pub, err := x509.ParsePKIXPublicKey(der)
	if err != nil {
		return nil, fmt.Errorf("update_public_key: %w", err)
	}

	key, ok := pub.(*ecdsa.PublicKey)
	if !ok || key.Curve != elliptic.P384() {
		return nil, errors.New("update_public_key must be an ECDSA P-384 key")
	}

	return key, nil
}

// UpdateHeader is the header line of a package.
type UpdateHeader struct {
	Version   string `json:"version"`
	Size      int64  `json:"size"`
	SHA256    string `json:"sha256"`
	Signature string `json:"signature"`
}

// UpdateImage is a checked package the module keeps.
type UpdateImage struct {
	UpdateHeader

	Files []string  `json:"files"`
	By    string    `json:"by"`
	At    time.Time `json:"at"`
}

// UpdateOffer is the package offered to one camera.
type UpdateOffer struct {
	Version string    `json:"version"`
	SHA256  string    `json:"sha256"`
	Size    int64     `json:"size"`
	Files   []string  `json:"files"`
	By      string    `json:"by"`
	At      time.Time `json:"at"`
}

// UpdateResult is what a camera last reported of an update.
type UpdateResult struct {
	Version string    `json:"version"`
	OK      bool      `json:"ok"`
	Reason  string    `json:"reason,omitempty"`
	At      time.Time `json:"at"`
}

type errUpdate struct{ detail string }

func (e errUpdate) Error() string { return e.detail }

func refusedPackage(detail string) error { return errUpdate{detail} }

// SetUpdates sets the data directory the operator granted ("" for none) and
// the key packages are signed with (nil for none).
func (s *Service) SetUpdates(dataDir string, key *ecdsa.PublicKey) {
	s.mu.Lock()
	s.dataDir, s.updateKey = dataDir, key
	s.mu.Unlock()
}

func (s *Service) updates() (dir string, key *ecdsa.PublicKey) {
	s.mu.Lock()
	defer s.mu.Unlock()

	if s.dataDir == "" {
		return "", s.updateKey
	}

	return filepath.Join(s.dataDir, "updates"), s.updateKey
}

// pageUploadUpdate takes a signed package for a camera and offers it. Only
// the person who paired the camera may.
func (s *Service) pageUploadUpdate(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")
	if !validCamera(id) {
		badRequest(w, "camera must be cam_ and 12 hex digits")

		return
	}

	if !s.ownPairing(w, r, id) {
		return
	}

	dir, key := s.updates()
	staged := routesapi.BodyFileOf(r)

	if dir == "" || staged == "" {
		problem(w, http.StatusServiceUnavailable, CodeUpdateUnavailable, "Updates are not set up",
			"Grant the extension its data directory and the upload route (Settings, Extensions, BuddyCam Local).", nil)

		return
	}

	if key == nil {
		problem(w, http.StatusServiceUnavailable, CodeUpdateKeyMissing, "No update key is configured",
			"Set the option update_public_key to the public key the packages are signed with.", nil)

		return
	}

	s.mu.Lock()
	base := s.dataDir
	s.mu.Unlock()

	by := routesapi.PrincipalOf(r)

	img, err := s.keepPackage(r.Context(), filepath.Join(base, filepath.FromSlash(staged)), dir, key, by)
	if err != nil {
		var refused errUpdate
		if errors.As(err, &refused) {
			problem(w, http.StatusBadRequest, CodeBadUpdate, "The update package was refused", refused.detail, nil)

			return
		}

		storeFailed(w, "The update package could not be kept")

		return
	}

	offer := UpdateOffer{Version: img.Version, SHA256: img.SHA256, Size: img.Size, Files: img.Files, By: by, At: img.At}
	if err := s.putJSON(r.Context(), "upoffer/"+id, offer); err != nil {
		storeFailed(w, "The update offer could not be stored")

		return
	}

	_ = s.store.Delete(r.Context(), "upresult/"+id)
	s.prunePackages(r.Context(), dir)

	answer(w, http.StatusOK, map[string]any{"offer": offer})
}

// pageWithdrawUpdate takes the offer back.
func (s *Service) pageWithdrawUpdate(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")
	if !validCamera(id) {
		badRequest(w, "camera must be cam_ and 12 hex digits")

		return
	}

	if !s.ownPairing(w, r, id) {
		return
	}

	if err := s.store.Delete(r.Context(), "upoffer/"+id); err != nil && !errors.Is(err, ErrNoRecord) {
		storeFailed(w, "The update offer could not be removed")

		return
	}

	if dir, _ := s.updates(); dir != "" {
		s.prunePackages(r.Context(), dir)
	}

	w.WriteHeader(http.StatusNoContent)
}

// keepPackage reads a staged upload, checks it and keeps the payload under
// its SHA-256.
func (s *Service) keepPackage(ctx context.Context, staged, dir string, key *ecdsa.PublicKey, by string) (UpdateImage, error) {
	f, err := os.Open(staged) //nolint:gosec // the host's staged file under our data directory.
	if err != nil {
		return UpdateImage{}, err
	}
	defer f.Close()

	br := bufio.NewReaderSize(f, maxHeaderBytes+len(updateMagic))

	magic := make([]byte, len(updateMagic))
	if _, err := io.ReadFull(br, magic); err != nil || string(magic) != updateMagic {
		return UpdateImage{}, refusedPackage("not a BuddyCam Local update package (.bclup)")
	}

	line, err := br.ReadSlice('\n')
	if err != nil || len(line) > maxHeaderBytes {
		return UpdateImage{}, refusedPackage("the header line is missing or too long")
	}

	var h UpdateHeader
	if err := json.Unmarshal(line, &h); err != nil {
		return UpdateImage{}, refusedPackage("the header is not JSON")
	}

	if err := checkUpdateHeader(h, key); err != nil {
		return UpdateImage{}, err
	}

	payload, err := io.ReadAll(io.LimitReader(br, maxPayloadBytes+1))
	if err != nil {
		return UpdateImage{}, err
	}

	if int64(len(payload)) != h.Size {
		return UpdateImage{}, refusedPackage(fmt.Sprintf("the payload has %d bytes, the header says %d", len(payload), h.Size))
	}

	sum := sha256.Sum256(payload)
	if hex.EncodeToString(sum[:]) != h.SHA256 {
		return UpdateImage{}, refusedPackage("the SHA-256 of the payload does not match the header")
	}

	files, err := checkPayload(payload, h.Version)
	if err != nil {
		return UpdateImage{}, err
	}

	if err := os.MkdirAll(dir, 0o700); err != nil {
		return UpdateImage{}, err
	}

	tmp, err := os.CreateTemp(dir, "upload-*")
	if err != nil {
		return UpdateImage{}, err
	}

	_, werr := tmp.Write(payload)
	if cerr := tmp.Close(); werr == nil {
		werr = cerr
	}

	if werr == nil {
		werr = os.Rename(tmp.Name(), filepath.Join(dir, h.SHA256+".bin"))
	}

	if werr != nil {
		_ = os.Remove(tmp.Name())

		return UpdateImage{}, werr
	}

	img := UpdateImage{UpdateHeader: h, Files: files, By: by, At: s.now().UTC()}
	if err := s.putJSON(ctx, "up/"+h.SHA256, img); err != nil {
		return UpdateImage{}, err
	}

	return img, nil
}

func checkUpdateHeader(h UpdateHeader, key *ecdsa.PublicKey) error {
	if !versionPattern.MatchString(h.Version) {
		return refusedPackage("the version must be three numbers, such as 0.3.0")
	}

	if h.Size < 1 || h.Size > maxPayloadBytes {
		return refusedPackage("the payload must be 1 byte to 2 MiB")
	}

	if raw, err := hex.DecodeString(h.SHA256); err != nil || len(raw) != sha256.Size || h.SHA256 != strings.ToLower(h.SHA256) {
		return refusedPackage("sha256 must be 64 lowercase hex digits")
	}

	sig, err := base64.StdEncoding.DecodeString(h.Signature)
	if err != nil || len(sig) > 104 { // DER of two 384-bit integers
		return refusedPackage("the signature is not base64 of an ECDSA signature")
	}

	digest := sha512.Sum384(UpdateMessage(h.Version, h.Size, h.SHA256))
	if !ecdsa.VerifyASN1(key, digest[:], sig) {
		return refusedPackage("the signature does not match the configured update key")
	}

	return nil
}

// checkPayload walks the file list as the camera will: known names, each
// once, sizes that add up, each file starting as it must, and VERSION equal
// to the header's version. camd is required.
func checkPayload(p []byte, version string) ([]string, error) {
	var names []string

	seen := map[string]bool{}

	for len(p) > 0 {
		nl := bytes.IndexByte(p, '\n')
		if nl < 0 || nl > 64 {
			return nil, refusedPackage("a file header in the payload is broken")
		}

		name, size, ok := strings.Cut(string(p[:nl]), " ")
		n, err := strconv.Atoi(size)

		if !ok || err != nil || n < 1 || n > len(p)-nl-1 {
			return nil, refusedPackage("a file size in the payload is wrong")
		}

		start, known := updateFiles[name]
		if !known || seen[name] {
			return nil, refusedPackage(fmt.Sprintf("the payload carries %q, which an update may not change or twice", name))
		}

		body := p[nl+1 : nl+1+n]
		if !bytes.HasPrefix(body, start) {
			return nil, refusedPackage(fmt.Sprintf("%s does not look like one", name))
		}

		if name == "VERSION" && strings.TrimSpace(string(body)) != version {
			return nil, refusedPackage("VERSION in the payload differs from the header")
		}

		seen[name] = true
		names = append(names, name)
		p = p[nl+1+n:]
	}

	if !seen["camd"] {
		return nil, refusedPackage("the payload has no camd")
	}

	return names, nil
}

// prunePackages removes kept packages no camera is offered any more.
func (s *Service) prunePackages(ctx context.Context, dir string) {
	offered := map[string]bool{}

	keys, _ := s.store.List(ctx, "upoffer/")
	for _, k := range keys {
		var o UpdateOffer
		if raw, err := s.store.Get(ctx, k); err == nil && json.Unmarshal(raw, &o) == nil {
			offered[o.SHA256] = true
		}
	}

	kept, _ := s.store.List(ctx, "up/")
	for _, k := range kept {
		sum := strings.TrimPrefix(k, "up/")
		if offered[sum] {
			continue
		}

		_ = os.Remove(filepath.Join(dir, sum+".bin"))
		_ = s.store.Delete(ctx, k)
	}
}

func (s *Service) offerOf(ctx context.Context, id string) (UpdateOffer, bool) {
	raw, err := s.store.Get(ctx, "upoffer/"+id)
	if err != nil {
		return UpdateOffer{}, false
	}

	var o UpdateOffer
	if json.Unmarshal(raw, &o) != nil {
		return UpdateOffer{}, false
	}

	return o, true
}

// updateFor is the offer the state answer carries for a camera: the package
// with its signature, unless the camera runs that version already.
func (s *Service) updateFor(ctx context.Context, id, running string) map[string]any {
	o, ok := s.offerOf(ctx, id)
	if !ok || o.Version == running {
		return nil
	}

	raw, err := s.store.Get(ctx, "up/"+o.SHA256)
	if err != nil {
		return nil
	}

	var img UpdateImage
	if json.Unmarshal(raw, &img) != nil {
		return nil
	}

	return map[string]any{"version": img.Version, "size": img.Size, "sha256": img.SHA256, "signature": img.Signature}
}

type chunkIn struct {
	Camera string `json:"camera"`
	Key    string `json:"key"`
	SHA256 string `json:"sha256"`
	Offset int64  `json:"offset"`
}

// deviceUpdateChunk answers up to 64 KiB of the package offered to the
// camera, as application/octet-stream. Only the offered package, only to the
// camera it is offered to.
func (s *Service) deviceUpdateChunk(w http.ResponseWriter, r *http.Request) {
	var in chunkIn
	if !decode(w, r, &in) {
		return
	}

	if !s.authCamera(w, r, in.Camera, in.Key) {
		return
	}

	o, ok := s.offerOf(r.Context(), in.Camera)
	dir, _ := s.updates()

	if !ok || o.SHA256 != in.SHA256 || dir == "" {
		problem(w, http.StatusNotFound, CodeNoUpdateOffer, "No such update is offered to this camera", "", nil)

		return
	}

	if in.Offset < 0 || in.Offset >= o.Size {
		badRequest(w, "offset outside the package")

		return
	}

	f, err := os.Open(filepath.Join(dir, o.SHA256+".bin"))
	if err != nil {
		problem(w, http.StatusNotFound, CodeNoUpdateOffer, "The offered package is gone; upload it again", "", nil)

		return
	}
	defer f.Close()

	n := min(int64(updateChunk), o.Size-in.Offset)
	buf := make([]byte, n)

	if _, err := f.ReadAt(buf, in.Offset); err != nil {
		problem(w, http.StatusNotFound, CodeNoUpdateOffer, "The offered package could not be read", "", nil)

		return
	}

	w.Header().Set("Content-Type", "application/octet-stream")
	w.Header().Set("Content-Length", strconv.FormatInt(n, 10))
	w.Header().Set("X-Content-Type-Options", "nosniff")
	w.WriteHeader(http.StatusOK)
	// Bytes of a checked, signed package for the camera, never HTML:
	// octet-stream with nosniff, so no browser renders it.
	_, _ = w.Write(buf) // nosemgrep: go.lang.security.audit.xss.no-direct-write-to-responsewriter.no-direct-write-to-responsewriter
}

type resultIn struct {
	Camera  string `json:"camera"`
	Key     string `json:"key"`
	Version string `json:"version"`
	OK      bool   `json:"ok"`
	Reason  string `json:"reason"`
}

// deviceUpdateResult keeps what a camera reports of an update. A camera
// running the offered version has nothing left to do, so the offer goes.
func (s *Service) deviceUpdateResult(w http.ResponseWriter, r *http.Request) {
	var in resultIn
	if !decode(w, r, &in) {
		return
	}

	if !s.authCamera(w, r, in.Camera, in.Key) {
		return
	}

	if !versionPattern.MatchString(in.Version) {
		badRequest(w, "version must be three numbers")

		return
	}

	res := UpdateResult{Version: in.Version, OK: in.OK, Reason: cleanReason(in.Reason), At: s.now().UTC()}
	if err := s.putJSON(r.Context(), "upresult/"+in.Camera, res); err != nil {
		storeFailed(w, "The update result could not be stored")

		return
	}

	// Done, or given up: the camera would only try the same package again.
	if o, ok := s.offerOf(r.Context(), in.Camera); ok && o.Version == in.Version {
		_ = s.store.Delete(r.Context(), "upoffer/"+in.Camera)

		if dir, _ := s.updates(); dir != "" {
			s.prunePackages(r.Context(), dir)
		}
	}

	answer(w, http.StatusOK, map[string]any{"result": res})
}

func cleanReason(s string) string {
	s = strings.Map(func(r rune) rune {
		if unicode.IsControl(r) {
			return ' '
		}

		return r
	}, strings.TrimSpace(s))

	if runes := []rune(s); len(runes) > maxReasonRunes {
		s = string(runes[:maxReasonRunes])
	}

	return s
}

// UpdateView is what the page shows of a camera's update.
type UpdateView struct {
	Offer  *UpdateOffer  `json:"offer,omitempty"`
	Result *UpdateResult `json:"result,omitempty"`
}

func (s *Service) updateViewOf(ctx context.Context, id string) *UpdateView {
	v := UpdateView{}

	if o, ok := s.offerOf(ctx, id); ok {
		v.Offer = &o
	}

	if raw, err := s.store.Get(ctx, "upresult/"+id); err == nil {
		var res UpdateResult
		if json.Unmarshal(raw, &res) == nil {
			v.Result = &res
		}
	}

	if v.Offer == nil && v.Result == nil {
		return nil
	}

	return &v
}
