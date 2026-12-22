package cam

import (
	"encoding/json"
	"io"
	"mime"
	"net/http"
)

// The codes of the device and page API (docs/device-api.md). They do not
// change meaning.
const (
	CodeBadRequest        = "camera/BAD_REQUEST"
	CodePairingRequired   = "camera/PAIRING_REQUIRED"
	CodeKeyRefused        = "camera/KEY_REFUSED"
	CodeUnknownCamera     = "camera/UNKNOWN_CAMERA"
	CodeWrongPairingCode  = "camera/WRONG_PAIRING_CODE"
	CodePairingLocked     = "camera/PAIRING_LOCKED"
	CodeNoPairing         = "camera/NO_PAIRING"
	CodeAlreadyPaired     = "camera/ALREADY_PAIRED"
	CodeNotYourPairing    = "camera/NOT_YOUR_PAIRING"
	CodePersonRequired    = "camera/PERSON_REQUIRED"
	CodeBadSetting        = "camera/BAD_SETTING"
	CodeOffline           = "camera/OFFLINE"
	CodeStoreUnavailable  = "camera/STORE_UNAVAILABLE"
	CodeTooManyUnpaired   = "camera/TOO_MANY_UNPAIRED"
	CodeUpdateUnavailable = "camera/UPDATE_UNAVAILABLE"
	CodeUpdateKeyMissing  = "camera/UPDATE_KEY_MISSING"
	CodeBadUpdate         = "camera/BAD_UPDATE"
	CodeNoUpdateOffer     = "camera/NO_UPDATE_OFFER"
)

// Problem is an RFC 9457 problem+json body.
type Problem struct {
	Type   string         `json:"type"`
	Status int            `json:"status"`
	Code   string         `json:"code"`
	Title  string         `json:"title"`
	Detail string         `json:"detail,omitempty"`
	Params map[string]any `json:"params,omitempty"`
}

func problem(w http.ResponseWriter, status int, code, title, detail string, params map[string]any) {
	w.Header().Set("Content-Type", "application/problem+json")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(Problem{
		Type: "about:blank", Status: status, Code: code, Title: title, Detail: detail, Params: params,
	})
}

func badRequest(w http.ResponseWriter, detail string) {
	problem(w, http.StatusBadRequest, CodeBadRequest, "The request is not one the camera API accepts", detail, nil)
}

// storeFailed answers a failed read or write of the module's records,
// without the host's error text.
func storeFailed(w http.ResponseWriter, title string) {
	problem(w, http.StatusServiceUnavailable, CodeStoreUnavailable, title,
		"The record store of Prusa Connect Local did not answer. Is a record backend declared under resources.db?", nil)
}

func unknownCamera(w http.ResponseWriter, id string) {
	problem(w, http.StatusNotFound, CodeUnknownCamera, "No such camera", id, nil)
}

func answer(w http.ResponseWriter, status int, body any) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(body)
}

// decode reads a JSON body into v. Bodies not declared as JSON are refused
// with 415, so a form another site can post without a preflight is never
// read. Unknown fields are ignored (newer firmware, older module).
// decode reads a camera's JSON body. Unknown fields are ignored, so a newer
// firmware may report more than this module knows.
func decode(w http.ResponseWriter, r *http.Request, v any) bool {
	return decodeBody(w, r, v, false)
}

// decodePage reads a body from the page. Unknown fields are refused: a
// misspelt or forbidden key (wifi_ssid, pcl_url) must not pass as "nothing
// to change", least of all for settings, which are replaced as a whole.
func decodePage(w http.ResponseWriter, r *http.Request, v any) bool {
	return decodeBody(w, r, v, true)
}

func decodeBody(w http.ResponseWriter, r *http.Request, v any, strict bool) bool {
	media, _, err := mime.ParseMediaType(r.Header.Get("Content-Type"))
	if err != nil || media != "application/json" {
		problem(w, http.StatusUnsupportedMediaType, CodeBadRequest, "The body must be JSON",
			"Content-Type must be application/json", nil)

		return false
	}

	dec := json.NewDecoder(io.LimitReader(r.Body, 1<<20))
	if strict {
		dec.DisallowUnknownFields()
	}

	if err := dec.Decode(v); err != nil {
		badRequest(w, err.Error())

		return false
	}

	return true
}
