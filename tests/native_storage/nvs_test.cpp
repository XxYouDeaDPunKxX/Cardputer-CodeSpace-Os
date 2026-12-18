#include "nvs_blob.hpp"
#include "csos/storage_diagnostic.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %u: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
static int initError=0,openError=0,getError=0,setError=0,commitError=0;
static unsigned handles=0,commits=0;
static std::int64_t clockUs=1000000;
std::int64_t esp_timer_get_time(){return clockUs;}
const char* esp_err_to_name(esp_err_t){return "fixture error";}
esp_err_t nvs_flash_init(){return initError;}
esp_err_t nvs_open(const char*,nvs_open_mode_t,nvs_handle_t* out){if(openError)return openError;*out=++handles;return 0;}
void nvs_close(nvs_handle_t){CHECK(handles);--handles;}
esp_err_t nvs_get_blob(nvs_handle_t,const char*,void* bytes,std::size_t* size){if(getError)return getError;*size=2;if(bytes)std::memcpy(bytes,"ok",2);return 0;}
esp_err_t nvs_set_blob(nvs_handle_t,const char*,const void*,std::size_t){return setError;}
esp_err_t nvs_commit(nvs_handle_t){++commits;return commitError;}
static void check(DiagnosticFault cause,int error,const char* archive,std::uint64_t serial){const auto d=storageDiagnostic();
    CHECK(d.serial==serial && d.atMs==1000 && d.cause==cause && d.nativeError==error && std::strcmp(d.archive,archive)==0);}
int main(){
    std::uint8_t bytes[8]{};std::size_t size=0;NvsBlobPort wifi("csos2_wifi","profiles");
    CHECK(!storageDiagnostic().serial);openError=ESP_ERR_NVS_NOT_FOUND;
    CHECK(wifi.read(bytes,sizeof bytes,size)==BlobResult::Missing && !storageDiagnostic().serial && !handles);
    openError=-11;CHECK(wifi.read(bytes,sizeof bytes,size)==BlobResult::Io);check(DiagnosticFault::StorageOpen,-11,"csos2_wifi",1);
    openError=0;getError=ESP_ERR_NVS_TYPE_MISMATCH;CHECK(wifi.read(bytes,sizeof bytes,size)==BlobResult::Corrupt && !handles);check(DiagnosticFault::StorageRead,getError,"csos2_wifi",2);
    getError=0;CHECK(wifi.read(bytes,sizeof bytes,size)==BlobResult::Ok && size==2 && !handles && storageDiagnostic().serial==2);
    setError=-22;CHECK(wifi.write(bytes,2)==BlobResult::WriteFailed && !handles);check(DiagnosticFault::StorageWrite,-22,"csos2_wifi",3);
    setError=0;CHECK(wifi.write(bytes,2)==BlobResult::Ok && handles==1);commitError=-33;
    CHECK(wifi.commit()==BlobResult::CommitFailed && !handles);check(DiagnosticFault::StorageCommit,-33,"csos2_wifi",4);
    commitError=0;CHECK(wifi.write(bytes,2)==BlobResult::Ok && wifi.commit()==BlobResult::Ok && !handles && storageDiagnostic().serial==4);
    NvsBlobPort access("csos2_access","credentials");initError=ESP_FAIL;CHECK(access.read(bytes,sizeof bytes,size)==BlobResult::Io && !handles);
    check(DiagnosticFault::StorageOpen,ESP_FAIL,"csos2_access",5);CHECK(commits==2);
    std::puts("PASS actual NVS adapter: copied precise SDK failure/namespace/time, ordinary missing/success silence, checked handle cleanup and no erase");
}
