"""Bounded diagnostic adapter and actual pinned SDK monitor characterization."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    root=Path(__file__).resolve().parents[1]
    cxx=os.environ.get('CXX') or shutil.which('g++')
    cc=os.environ.get('CC') or shutil.which('gcc')
    if not cxx or not cc:raise SystemExit('Set CXX and CC to host compilers.')
    env=dict(os.environ,PATH=str(Path(cxx).parent)+os.pathsep+os.environ['PATH'])
    parent=root/'.local/tests';parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as temporary:
        build=Path(temporary);exe=build/'probe.exe'
        for enabled in (1,0):
            flags=['-std=c++17','-O2','-pthread','-Wall','-Wextra','-Werror',f'-DCONFIG_CSOS_ADMISSION_PROBE={enabled}']
            for name in ('tests/native_admission/idf','tests/native_ble/idf','tests/native_transport/idf','firmware/components/csos_device/include'):
                flags+=['-I',str(root/name)]
            subprocess.run([cxx,*flags,str(root/'tests/native_admission/probe_test.cpp'),str(root/'tests/native_admission/transport.cpp'),
                            str(root/'firmware/components/csos_device/admission_probe_device.cpp'),
                            *(['-Wl,--wrap=esp_transport_write'] if enabled else []),'-o',str(exe)],check=True,env=env)
            subprocess.run([str(exe),*(['off'] if not enabled else [])],check=True,env=env,timeout=10)
            if enabled:subprocess.run([str(exe),'init-failure'],check=True,env=env,timeout=10)
        # Use the actual SDK state and start/stop bodies, not a model of them.
        sdk=(root/'.tools/idf544/components/heap/heap_caps.c').read_text()
        start=sdk.index('static struct {\n    size_t *values;')
        body=sdk[start:sdk.index('\nvoid heap_caps_get_info(',start)]
        prelude=r'''
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;
typedef int multi_heap_lock_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define MULTI_HEAP_LOCK_STATIC_INITIALIZER 0
#define MULTI_HEAP_LOCK(p) ((void)(p))
#define MULTI_HEAP_UNLOCK(p) ((void)(p))
#define MALLOC_CAP_DEFAULT 0
typedef struct {size_t free,min;} TestHeap;
typedef struct heap_t {TestHeap* heap;struct heap_t* next;} heap_t;
static TestHeap heaps[2]={{500,200},{600,300}};
static heap_t tail={&heaps[1],NULL},head={&heaps[0],&tail};
static heap_t* registered_heaps=&head;
#define SLIST_FIRST(list) (*(list))
#define SLIST_NEXT(heap,field) ((heap)->next)
#define SLIST_FOREACH(heap,list,field) for((heap)=SLIST_FIRST(list);(heap);(heap)=SLIST_NEXT(heap,field))
static unsigned allocations,frees;
static void* heap_caps_malloc(size_t n,int caps){(void)caps;allocations++;return malloc(n);}
static void heap_caps_free(void* p){assert(p);frees++;free(p);}
static size_t multi_heap_reset_minimum_free_bytes(TestHeap* h){size_t old=h->min;h->min=h->free;return old;}
static void multi_heap_restore_minimum_free_bytes(TestHeap* h,size_t n){if(h->min>n)h->min=n;}
'''
        main=r'''
int main(void){
    assert(heap_caps_monitor_local_minimum_free_size_start()==ESP_OK && allocations==1);
    assert(heaps[0].min==500 && heaps[1].min==600);
    heaps[0].free=450;heaps[0].min=100;
    assert(heap_caps_monitor_local_minimum_free_size_start()==ESP_OK && allocations==1);
    assert(heaps[0].min==450 && heaps[1].min==600);
    assert(heap_caps_monitor_local_minimum_free_size_stop()==ESP_OK && frees==1);
    assert(heaps[0].min==100 && heaps[1].min==300);
    assert(heap_caps_monitor_local_minimum_free_size_stop()==ESP_FAIL);
    puts("PASS actual IDF5.4.4 monitor: first allocation, allocation-free active reset, restoration and inactive stop");
}
'''
        source=build/'monitor.c';source.write_text(prelude+body+main)
        subprocess.run([cc,'-std=c11','-Wall','-Wextra','-Werror',str(source),'-o',str(exe)],check=True,env=env)
        subprocess.run([str(exe)],check=True,env=env,timeout=10)


if __name__=='__main__':main()
