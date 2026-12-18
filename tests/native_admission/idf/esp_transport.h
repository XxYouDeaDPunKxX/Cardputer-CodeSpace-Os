#pragma once
using esp_transport_handle_t=void*;
extern "C" int esp_transport_write(esp_transport_handle_t,const char*,int,int);
