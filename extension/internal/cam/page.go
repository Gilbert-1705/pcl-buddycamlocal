package cam

import (
	"encoding/json"
	"errors"
	"net/http"
	"sort"
	"strings"
	"unicode/utf8"

	"github.com/prusa3d/prusa-connect/sdk/routesapi"
)

// CameraView is one camera as the page lists it. It never holds the pending
// picture password.
type CameraView struct {
	ID              string      `json:"id"`
	Name            string      `json:"name"`
	Firmware        string      `json:"firmware"`
	FirstSeen       string      `json:"first_seen"`
	LastSeen        string      `json:"last_seen"`
	SettingsRev     int         `json:"settings_rev"`
	Settings        Settings    `json:"settings"`
	PasswordPending bool        `json:"password_pending"`
	PasswordSetAt   string      `json:"password_set_at,omitempty"`
	Live            *Live       `json:"live"`
	Pairing         PairingView `json:"pairing"`
	LogAsked        bool        `json:"log_asked"`
	Log             *LogUpload  `json:"log,omitempty"`
	MayChange       bool        `json:"may_change"`
	Update          *UpdateView `json:"update,omitempty"`
	// Address is what a camera asking to be paired gave as its own, for the
	// link to its picture. Empty once paired: then live.ip has it.
	Address string `json:"address,omitempty"`
}

const timeFormat = "2006-01-02T15:04:05Z07:00"

func (s *Service) pageCameras(w http.ResponseWriter, r *http.Request) {
	keys, err := s.store.List(r.Context(), "camera/")
	if err != nil {
		storeFailed(w, "The cameras could not be read")

		return
	}

	principal := routesapi.PrincipalOf(r)
	now := s.now()
	out := []CameraView{}

	for _, k := range keys {
		id := strings.TrimPrefix(k, "camera/")

		rec, err := s.record(r.Context(), id)
		if err != nil {
			continue
		}

		v := CameraView{
			ID: rec.ID, Name: rec.Name, Firmware: rec.Firmware,
			FirstSeen: rec.FirstSeen.Format(timeFormat), LastSeen: rec.LastSeen.Format(timeFormat),
			SettingsRev: rec.SettingsRev, Settings: rec.Settings, PasswordPending: rec.PendingPassword != "",
			Pairing: s.pairingView(r.Context(), id, principal),
		}
		if rec.PasswordSetAt != nil {
			v.PasswordSetAt = rec.PasswordSetAt.Format(timeFormat)
		}

		if p, ok := s.pairing(r.Context(), id); ok {
			v.MayChange = p.PairedBy != "" && p.PairedBy == principal
		}

		v.Update = s.updateViewOf(r.Context(), id)

		if raw, err := s.store.Get(r.Context(), "log/"+id); err == nil {
			var up LogUpload
			if json.Unmarshal(raw, &up) == nil {
				if now.Sub(up.At) < logKeepFor {
					v.Log = &up
				} else {
					_ = s.store.Delete(r.Context(), "log/"+id)
				}
			}
		}

		s.mu.Lock()
		if l, ok := s.live[id]; ok {
			cp := *l
			cp.Online = now.Sub(l.SeenAt) < onlineFor
			v.Live = &cp
		}

		_, v.LogAsked = s.logAsked[id]
		s.mu.Unlock()

		out = append(out, v)
	}

	// Cameras asking to be paired that have no record yet: only in memory.
	seen := map[string]bool{}
	for _, v := range out {
		seen[v.ID] = true
	}

	s.mu.Lock()
	s.dropExpiredPairings()

	for id, p := range s.pendings {
		if seen[id] {
			continue
		}

		exp := p.expires
		out = append(out, CameraView{
			ID: id, Name: "Camera " + id[len(id)-4:], Firmware: p.firmware,
			FirstSeen: p.firstSeen.UTC().Format(timeFormat), LastSeen: p.lastSeen.UTC().Format(timeFormat),
			Pairing: PairingView{State: "pending", PendingExpires: &exp}, Address: p.address,
		})
	}

	for i := range out {
		if p, ok := s.pendings[out[i].ID]; ok && out[i].Pairing.State == "pending" {
			out[i].Address = p.address
			out[i].LastSeen = p.lastSeen.UTC().Format(timeFormat)
		}
	}
	s.mu.Unlock()

	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	dir, key := s.updates()
	answer(w, http.StatusOK, map[string]any{"cameras": out, "updates": dir != "" && key != nil})
}

type renameIn struct {
	Name string `json:"name"`
}

func (s *Service) pageRename(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")

	rec, err := s.record(r.Context(), id)
	if err != nil {
		unknownCamera(w, id)

		return
	}

	// A paired camera is renamed by the person who paired it; one that is
	// not paired has nobody it belongs to.
	if _, paired := s.pairing(r.Context(), id); paired && !s.ownPairing(w, r, id) {
		return
	}

	var in renameIn
	if !decodePage(w, r, &in) {
		return
	}

	name := strings.TrimSpace(in.Name)
	if name == "" || utf8.RuneCountInString(name) > 40 {
		problem(w, http.StatusBadRequest, CodeBadSetting, "A name is 1 to 40 characters", "", map[string]any{"key": "name"})

		return
	}

	rec.Name = name
	if err := s.putJSON(r.Context(), "camera/"+id, rec); err != nil {
		storeFailed(w, "The camera could not be stored")

		return
	}

	answer(w, http.StatusOK, map[string]any{"id": id, "name": name})
}

// ownPairing answers the problem and reports false unless the camera is
// paired by the person of the request. A pairing stored without a person
// allows nobody.
func (s *Service) ownPairing(w http.ResponseWriter, r *http.Request, id string) bool {
	p, ok := s.pairing(r.Context(), id)
	if !ok {
		problem(w, http.StatusNotFound, CodeNoPairing, "The camera is not paired", id, nil)

		return false
	}

	if p.PairedBy == "" || p.PairedBy != routesapi.PrincipalOf(r) {
		problem(w, http.StatusForbidden, CodeNotYourPairing, "Only the person who paired the camera may do this", "", nil)

		return false
	}

	return true
}

func (s *Service) pageSettings(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")

	rec, err := s.record(r.Context(), id)
	if err != nil {
		unknownCamera(w, id)

		return
	}

	if !s.ownPairing(w, r, id) {
		return
	}

	var in SettingsIn
	if !decodePage(w, r, &in) {
		return
	}

	if err := in.Check(); err != nil {
		var se *SettingError
		if errors.As(err, &se) {
			problem(w, http.StatusBadRequest, CodeBadSetting, "A setting is not allowed", se.Reason, map[string]any{"key": se.Key})
		} else {
			badRequest(w, err.Error())
		}

		return
	}

	rec.Settings = in.Settings
	if in.StillPassword != nil {
		rec.PendingPassword = *in.StillPassword
	}

	rec.SettingsRev++
	if err := s.putJSON(r.Context(), "camera/"+id, rec); err != nil {
		storeFailed(w, "The settings could not be stored")

		return
	}

	answer(w, http.StatusOK, map[string]any{"settings_rev": rec.SettingsRev})
}

func (s *Service) online(id string) bool {
	s.mu.Lock()
	defer s.mu.Unlock()

	l, ok := s.live[id]

	return ok && s.now().Sub(l.SeenAt) < onlineFor
}

func (s *Service) pageAskLog(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")

	if _, err := s.record(r.Context(), id); err != nil {
		unknownCamera(w, id)

		return
	}

	// Any person who may operate the module may ask for the logs and read
	// them: they hold no secrets (docs/device-api.md), and asking only makes
	// the camera send them once (docs/security-notes.md).
	if _, paired := s.pairing(r.Context(), id); !paired {
		problem(w, http.StatusNotFound, CodeNoPairing, "The camera is not paired", id, nil)

		return
	}

	if !s.online(id) {
		problem(w, http.StatusConflict, CodeOffline, "The camera has not reported for 30 seconds", "", nil)

		return
	}

	s.mu.Lock()
	s.logAsked[id] = token("lg_")
	s.mu.Unlock()

	answer(w, http.StatusAccepted, map[string]any{"log_asked": true})
}

type restartIn struct {
	What string `json:"what"`
}

func (s *Service) pageRestart(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")

	if _, err := s.record(r.Context(), id); err != nil {
		unknownCamera(w, id)

		return
	}

	if !s.ownPairing(w, r, id) {
		return
	}

	var in restartIn
	if !decodePage(w, r, &in) {
		return
	}

	if in.What != "camd" && in.What != "camera" {
		badRequest(w, `what is "camd" or "camera"`)

		return
	}

	if !s.online(id) {
		problem(w, http.StatusConflict, CodeOffline, "The camera has not reported for 30 seconds", "", nil)

		return
	}

	s.mu.Lock()
	s.restart[id] = in.What
	s.mu.Unlock()

	answer(w, http.StatusAccepted, map[string]any{"restart": in.What})
}

// pageForget removes a camera that is not paired (one that asked once and
// was never paired, or was unpaired). Such a camera belongs to nobody, so
// any person who may operate the module may forget it; a paired one has to
// be unpaired by its pairer first.
func (s *Service) pageForget(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")

	if _, err := s.record(r.Context(), id); err != nil {
		// A camera that only asked to be paired: drop the request.
		s.mu.Lock()
		_, asking := s.pendings[id]
		delete(s.pendings, id)
		s.mu.Unlock()

		if !asking {
			unknownCamera(w, id)

			return
		}

		w.WriteHeader(http.StatusNoContent)

		return
	}

	if _, paired := s.pairing(r.Context(), id); paired {
		problem(w, http.StatusConflict, CodeAlreadyPaired, "Unpair the camera first", "", nil)

		return
	}

	for _, k := range []string{"camera/", "log/"} {
		if err := s.store.Delete(r.Context(), k+id); err != nil {
			storeFailed(w, "The camera could not be removed")

			return
		}
	}

	s.mu.Lock()
	delete(s.live, id)
	delete(s.pendings, id)
	delete(s.logAsked, id)
	delete(s.restart, id)
	s.mu.Unlock()

	w.WriteHeader(http.StatusNoContent)
}
