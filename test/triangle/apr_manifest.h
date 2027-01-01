/* Controlled test mode: accept one explicit local APR manifest for this process only.
 * Nothing is registered and no variable outlives the process. */
#ifndef APR_MANIFEST_H
#define APR_MANIFEST_H
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
#ifdef __x86_64__
#define APR_DLL "apr_v3dv_x64"      /* programs that run under emulation */
#else
#define APR_DLL "apr_v3dv"
#endif
static int apr_select_manifest(const char *file,char dll[MAX_PATH]){
    char full[MAX_PATH],text[4096],*name;
    DWORD n=GetFullPathNameA(file,sizeof(full),full,&name);
    if(!n || n>=sizeof(full) || !name || _stricmp(name,APR_DLL "_icd.json")){puts("Manifest must be named " APR_DLL "_icd.json");return 0;}
    FILE *f=fopen(full,"rb");
    if(!f){puts("Manifest not readable");return 0;}
    size_t len=fread(text,1,sizeof(text)-1,f);
    fclose(f);text[len]=0;
    if(!strstr(text,"\"library_path\": \".\\\\" APR_DLL ".dll\"")){puts("Manifest does not name the local " APR_DLL ".dll");return 0;}
    memcpy(dll,full,(size_t)(name-full));dll[name-full]=0;
    if(strlen(dll)+sizeof(APR_DLL ".dll")>MAX_PATH)return 0;
    strcat(dll,APR_DLL ".dll");
    if(GetFileAttributesA(dll)==INVALID_FILE_ATTRIBUTES){puts(APR_DLL ".dll missing next to the manifest");return 0;}
    printf("Controlled mode, manifest %s\n",full);
    return SetEnvironmentVariableA("VK_DRIVER_FILES",full)!=0;
}
static int apr_dll_is_loaded(const char *dll){
    char path[MAX_PATH];
    HMODULE m=GetModuleHandleA(APR_DLL ".dll");
    return m && GetModuleFileNameA(m,path,sizeof(path)) && !_stricmp(path,dll);
}
/* The render must not have come through Direct3D or a software rasterizer. */
static int apr_no_d3d(void){
    HMODULE m[512];DWORD need=0;int ok=1;
    if(!K32EnumProcessModules(GetCurrentProcess(),m,sizeof(m),&need) || need>sizeof(m))return 0;
    static const char *bad[]={"d3d9","d3d10","d3d11","d3d12","vc7umd","dzn","lvp","swiftshader","opengl32","libgallium"};
    for(DWORD i=0;i<need/sizeof(m[0]);i++){
        char name[MAX_PATH];
        if(!K32GetModuleBaseNameA(GetCurrentProcess(),m[i],name,sizeof(name)))continue;
        _strlwr(name);
        for(size_t b=0;b<sizeof(bad)/sizeof(bad[0]);b++)
            if(strstr(name,bad[b])){printf("Unexpected module %s\n",name);ok=0;}
    }
    if(ok)puts("No Direct3D or software renderer module in the process");
    return ok;
}
#endif