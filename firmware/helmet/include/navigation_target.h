#pragma once
#include <ArduinoJson.h>
#include <stddef.h>

void navigation_init();
bool navigation_accept(JsonVariantConst request, const char** error);
const char* navigation_request_id();
bool navigation_confirmed();
void navigation_summary(char* output, size_t capacity);
