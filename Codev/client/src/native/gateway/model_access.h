#pragma once
#include "config.h"
namespace codev {
Json modelSource(const string& path, const string& source, const Json& models);
void configureModels(Json& peer, const string& path, const Json& selection);
void loadModels(Json& cfg, const string& path);
Json modelCatalog(const Json& cfg, const string& peer);
}  // namespace codev
