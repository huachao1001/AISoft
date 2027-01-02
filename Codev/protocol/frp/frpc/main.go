// Package main embeds the FRP client in the desktop gateway. No FRP shell,
// generic proxy configuration, dashboard or subprocess is exposed to clients.
package main

import "C"
import (
	"context"
	"encoding/json"
	"net/url"
	"os"
	"sync"

	"github.com/fatedier/frp/client"
	v1 "github.com/fatedier/frp/pkg/config/v1"
	"github.com/fatedier/frp/pkg/config/v1/validation"
	"github.com/fatedier/frp/pkg/util/log"
	logger "github.com/fatedier/golib/log"
)

type route struct {
	Name, Secret string
	Port         int
}
type settings struct {
	Server, Token, Ticket, Stun string
	Port                        int
	RelayOnly                   bool
	DirectOnly                  bool
	Providers                   []route
	Visitors                    []route
}

var stop context.CancelFunc
var setup sync.Once

//export CodevStopClient
func CodevStopClient() {
	if stop != nil {
		stop()
		stop = nil
	}
}

//export CodevStartClient
func CodevStartClient(input *C.char) C.int {
	setup.Do(func() { log.Logger = logger.New(logger.WithOutput(os.Stderr), logger.WithLevel(log.WarnLevel)) })
	var s settings
	if json.Unmarshal([]byte(C.GoString(input)), &s) != nil {
		return 1
	}
	u, err := url.Parse(s.Server)
	if err != nil || u.Hostname() == "" || s.Port < 1 || s.Port > 65535 || s.Ticket == "" || s.Token == "" || (s.RelayOnly && s.DirectOnly) {
		return 2
	}
	retry := false
	cfg := &v1.ClientCommonConfig{ServerAddr: u.Hostname(), ServerPort: s.Port, LoginFailExit: &retry, NatHoleSTUNServer: s.Stun,
		Metadatas: map[string]string{"ticket": s.Ticket}}
	cfg.Auth.Token = s.Token
	cfg.Auth.AdditionalScopes = []v1.AuthScope{v1.AuthScopeHeartBeats, v1.AuthScopeNewWorkConns}
	if cfg.Complete() != nil {
		return 3
	}
	var proxies []v1.ProxyConfigurer
	for _, r := range s.Providers {
		base := v1.ProxyBaseConfig{Name: r.Name + "-relay", Type: "stcp", ProxyBackend: v1.ProxyBackend{LocalIP: "127.0.0.1", LocalPort: r.Port}}
		if !s.DirectOnly {
			proxies = append(proxies, &v1.STCPProxyConfig{ProxyBaseConfig: base, Secretkey: r.Secret})
		}
		if !s.RelayOnly {
			base.Name = r.Name + "-direct"
			base.Type = "xtcp"
			proxies = append(proxies, &v1.XTCPProxyConfig{ProxyBaseConfig: base, Secretkey: r.Secret})
		}
	}
	var visitors []v1.VisitorConfigurer
	for _, r := range s.Visitors {
		base := v1.VisitorBaseConfig{Name: r.Name + "-in-relay", Type: "stcp", ServerName: r.Name + "-relay", SecretKey: r.Secret, BindAddr: "127.0.0.1", BindPort: r.Port}
		if !s.RelayOnly {
			base.BindPort = -1
		}
		fallback := ""
		if !s.DirectOnly {
			visitors = append(visitors, &v1.STCPVisitorConfig{VisitorBaseConfig: base})
			fallback = base.Name
		}
		if !s.RelayOnly {
			base.Name = r.Name + "-in-direct"
			base.Type = "xtcp"
			base.ServerName = r.Name + "-direct"
			base.BindPort = r.Port
			visitors = append(visitors, &v1.XTCPVisitorConfig{VisitorBaseConfig: base, FallbackTo: fallback, FallbackTimeoutMs: 1500})
		}
	}
	for _, p := range proxies {
		p.Complete(cfg.User)
	}
	for _, v := range visitors {
		v.Complete(cfg)
	}
	if _, err = validation.ValidateAllClientConfig(cfg, proxies, visitors); err != nil {
		return 4
	}
	svc, err := client.NewService(client.ServiceOptions{Common: cfg, ProxyCfgs: proxies, VisitorCfgs: visitors})
	if err != nil {
		return 5
	}
	ctx, cancel := context.WithCancel(context.Background())
	stop = cancel
	go svc.Run(ctx)
	return 0
}
func main() {}
