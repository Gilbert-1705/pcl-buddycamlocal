package cam

import (
	"fmt"
	"regexp"
	"unicode/utf8"
)

// Settings are the camera settings a person may change on the page. Each is
// nil until set; the camera keeps its own value (camera.conf) for a nil one.
// The rules are the firmware's (firmware/src/config.c) and the generator's
// (ui/src/conf.ts). Wi-Fi, address, NTP and the Connect Local link are not
// here: they stay on the card, so a mistake from the network cannot take the
// camera off the network.
//
// The picture password is not part of Settings: it is kept apart (Record.
// PendingPassword) and only until the camera applied it.
type Settings struct {
	Width              *int    `json:"width,omitempty"`
	Height             *int    `json:"height,omitempty"`
	Flip               *int    `json:"flip,omitempty"`
	StillQuality       *int    `json:"still_quality,omitempty"`
	StillMinIntervalMs *int    `json:"still_min_interval_ms,omitempty"`
	StillMaxClients    *int    `json:"still_max_clients,omitempty"`
	StillUser          *string `json:"still_user,omitempty"`
	IRCut              *int    `json:"ircut,omitempty"`
	LED                *int    `json:"led,omitempty"`
	RTSP               *int    `json:"rtsp,omitempty"`
	RTSPFps            *int    `json:"rtsp_fps,omitempty"`
	RTSPKbps           *int    `json:"rtsp_kbps,omitempty"`
}

// SettingsIn is what the page sends: the settings, and a new picture
// password when it is to change.
type SettingsIn struct {
	Settings
	StillPassword *string `json:"still_password,omitempty"`
}

// sizes the sensor can be scaled to (ui/src/conf.ts).
//
//nolint:gochecknoglobals // a closed table, read and never written.
var sizes = [][2]int{{1920, 1080}, {1280, 720}, {960, 540}, {640, 360}}

var stillUser = regexp.MustCompile(`^[A-Za-z0-9._-]{1,32}$`)

// SettingError names the setting that was refused.
type SettingError struct {
	Key    string
	Reason string
}

func (e *SettingError) Error() string { return e.Key + ": " + e.Reason }

func between(key string, v *int, lo, hi int) error {
	if v != nil && (*v < lo || *v > hi) {
		return &SettingError{key, fmt.Sprintf("%d to %d", lo, hi)}
	}

	return nil
}

func bit(key string, v *int) error { return between(key, v, 0, 1) }

// Check reports the first setting that is not allowed.
func (in SettingsIn) Check() error {
	s := in.Settings

	if (s.Width == nil) != (s.Height == nil) {
		return &SettingError{"width", "width and height go together"}
	}

	if s.Width != nil {
		ok := false
		for _, wh := range sizes {
			ok = ok || (wh[0] == *s.Width && wh[1] == *s.Height)
		}

		if !ok {
			return &SettingError{"width", "one of 1920x1080, 1280x720, 960x540, 640x360"}
		}
	}

	for _, err := range []error{
		between("flip", s.Flip, 0, 3),
		between("still_quality", s.StillQuality, 1, 99),
		between("still_min_interval_ms", s.StillMinIntervalMs, 0, 10000),
		between("still_max_clients", s.StillMaxClients, 1, 8),
		bit("ircut", s.IRCut),
		bit("led", s.LED),
		bit("rtsp", s.RTSP),
		between("rtsp_fps", s.RTSPFps, 5, 30),
		between("rtsp_kbps", s.RTSPKbps, 250, 6000),
	} {
		if err != nil {
			return err
		}
	}

	if s.StillUser != nil && !stillUser.MatchString(*s.StillUser) {
		return &SettingError{"still_user", "letters, digits, . _ -, 1 to 32 characters"}
	}

	if p := in.StillPassword; p != nil {
		n := utf8.RuneCountInString(*p)
		if !utf8.ValidString(*p) || n < 12 || len(*p) > 64 {
			return &SettingError{"still_password", "12 to 64 characters"}
		}

		for _, r := range *p {
			if r < 0x20 || r == 0x7f {
				return &SettingError{"still_password", "no control characters"}
			}
		}
	}

	return nil
}

// forCamera is what goes out to the camera: the settings, and the pending
// password while there is one.
func forCamera(rec Record) map[string]any {
	out := map[string]any{}
	s := rec.Settings

	putInt := func(k string, v *int) {
		if v != nil {
			out[k] = *v
		}
	}

	putInt("width", s.Width)
	putInt("height", s.Height)
	putInt("flip", s.Flip)
	putInt("still_quality", s.StillQuality)
	putInt("still_min_interval_ms", s.StillMinIntervalMs)
	putInt("still_max_clients", s.StillMaxClients)
	putInt("ircut", s.IRCut)
	putInt("led", s.LED)
	putInt("rtsp", s.RTSP)
	putInt("rtsp_fps", s.RTSPFps)
	putInt("rtsp_kbps", s.RTSPKbps)

	if s.StillUser != nil {
		out["still_user"] = *s.StillUser
	}

	if rec.PendingPassword != "" {
		out["still_password"] = rec.PendingPassword
	}

	return out
}
