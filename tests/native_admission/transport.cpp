#include "esp_transport.h"
int fakeTransportWrite(esp_transport_handle_t,const char*,int,int);
// Separate translation unit: GNU --wrap redirects undefined references.
extern "C" int esp_transport_write(esp_transport_handle_t t,const char* bytes,int n,int timeout){
    return fakeTransportWrite(t,bytes,n,timeout);
}
