#pragma once

#include "CGTShare.h"
#include <string>

// The FASM2 backend emits PE64 assembly through the RTCG host ABI.
std::string generateFasm2(TCodeGenTools &tools, id_sdk root);
