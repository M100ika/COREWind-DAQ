#pragma once

#if __has_include("secrets.h")
#include "secrets.h"
#define CW_SECRETS_ARE_DEFAULT 0
#else
#include "secrets.example.h"
#define CW_SECRETS_ARE_DEFAULT 1
#endif
