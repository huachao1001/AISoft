// Package main embeds only the FRP server in the Codev server binary.
package main

import "C"
import (
	"context"
	"encoding/json"
	"net"
	"net/http"
	"os"
	"strings"
	"sync"
	"time"

	v1 "github.com/fatedier/frp/pkg/config/v1"
	"github.com/fatedier/frp/pkg/config/v1/validation"
	"github.com/fatedier/frp/pkg/util/log"
	"github.com/fatedier/frp/server"
	logger "github.com/fatedier/golib/log"
)

// FRP's callback is private to the process on an ephemeral loopback port.
// Tickets exist only while the authenticated Codev agent socket is live.
var agents sync.Map

//export CodevGrant
func CodevGrant(ticket, device *C.char) {
	t, id := C.GoString(ticket), C.GoString(device)
	if id == "" {
		agents.Delete(t)
	} else {
		agents.Store(t, id)
	}
}

func authorize(w http.ResponseWriter, r *http.Request) {
	var req struct {
		Op      string
		Content struct {
			Metas map[string]string
			User  json.RawMessage
			Name  string `json:"proxy_name"`
			Kind  string `json:"proxy_type"`
		}
	}
	err := json.NewDecoder(http.MaxBytesReader(w, r.Body, 16384)).Decode(&req)
	meta := req.Content.Metas
	if req.Op != "Login" {
		var info struct{ Metas map[string]string }
		err = json.Unmarshal(req.Content.User, &info)
		meta = info.Metas
	}
	id, ok := agents.Load(meta["ticket"])
	allowed := err == nil && ok
	if allowed && req.Op == "NewProxy" {
		allowed = (req.Content.Kind == "stcp" || req.Content.Kind == "xtcp") && strings.HasPrefix(req.Content.Name, "cv-"+id.(string)+"-")
	}
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(map[string]any{"reject": !allowed, "reject_reason": "inactive Codev device or invalid service", "unchange": true})
}

//export CodevStartServer
func CodevStartServer(bind, token *C.char, port C.int) C.int {
	log.Logger = logger.New(logger.WithOutput(os.Stderr), logger.WithLevel(log.WarnLevel))
	loop, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		return 1
	}
	cfg := &v1.ServerConfig{BindAddr: C.GoString(bind), BindPort: int(port), ProxyBindAddr: "127.0.0.1"}
	cfg.Transport.TLS.Force = true
	cfg.Auth.Token = C.GoString(token)
	cfg.Auth.AdditionalScopes = []v1.AuthScope{v1.AuthScopeHeartBeats, v1.AuthScopeNewWorkConns}
	cfg.HTTPPlugins = []v1.HTTPPluginOptions{{Name: "codev", Addr: loop.Addr().String(), Path: "/auth", Ops: []string{"Login", "NewProxy", "Ping", "NewWorkConn"}}}
	if cfg.Complete() != nil {
		loop.Close()
		return 2
	}
	if _, err = validation.ValidateServerConfig(cfg); err != nil {
		loop.Close()
		return 3
	}
	svc, err := server.NewService(cfg)
	if err != nil {
		loop.Close()
		return 4
	}
	handler := &http.Server{Handler: http.HandlerFunc(authorize), ReadTimeout: 4 * time.Second, WriteTimeout: 4 * time.Second}
	go handler.Serve(loop)
	go svc.Run(context.Background())
	return 0
}
func main() {}
