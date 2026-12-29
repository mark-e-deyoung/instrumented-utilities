/* Synthetic self-test only. All handles are created and destroyed here. */
#define COBJMACROS
#define UNICODE
#include <windows.h>
#include <oleacc.h>
#include <stdio.h>
static HWND button, field;
static unsigned applied, changes;
static LRESULT CALLBACK view(HWND w,UINT m,WPARAM a,LPARAM b) {
    if(m==WM_COMMAND && b && (HWND)b==field && HIWORD(a)==EN_CHANGE) changes++;
    if(m==WM_COMMAND && b && (HWND)b==button && HIWORD(a)==BN_CLICKED && IsWindowEnabled(button)) applied++;
    return DefWindowProcW(w,m,a,b);
}
static int read_value(HWND h,const WCHAR *want) {
    IAccessible *acc=NULL;
    HRESULT hr=AccessibleObjectFromWindow(h,OBJID_CLIENT,&IID_IAccessible,(void**)&acc);
    if(FAILED(hr)||!acc) return 0;
    VARIANT child={0}, role={0};
    child.vt=VT_I4; child.lVal=CHILDID_SELF;
    BSTR val=NULL;
    HRESULT r=IAccessible_get_accRole(acc,child,&role);
    HRESULT v=IAccessible_get_accValue(acc,child,&val);
    int ok=SUCCEEDED(r)&&role.vt==VT_I4&&role.lVal==ROLE_SYSTEM_TEXT&&
        SUCCEEDED(v)&&val&&wcscmp(val,want)==0;
    VariantClear(&role); SysFreeString(val); IAccessible_Release(acc);
    return ok;
}
int main(void) {
    if(FAILED(OleInitialize(NULL))) return 2;
    WNDCLASSW cls={0}; cls.hInstance=GetModuleHandleW(NULL);
    cls.lpfnWndProc=view; cls.lpszClassName=L"OwnedSample";
    if(!RegisterClassW(&cls)) return 3;
    HWND w=CreateWindowW(cls.lpszClassName,L"Accessibility sample",WS_OVERLAPPEDWINDOW,
        20,20,440,200,NULL,NULL,cls.hInstance,NULL);
    if(!w) return 4;
    field=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP,
        10,10,360,35,w,(HMENU)101,cls.hInstance,NULL);
    button=CreateWindowW(L"BUTTON",L"Apply",WS_CHILD|WS_VISIBLE|WS_TABSTOP,
        10,60,120,35,w,(HMENU)102,cls.hInstance,NULL);
    if(!field||!button) return 5;
    ShowWindow(w,SW_SHOW); UpdateWindow(w); SetActiveWindow(w);
    const WCHAR *labels[]={L"Apply",L"\x00dc" L"bernehmen",L"\x0e15\x0e01\x0e25\x0e07"};
    unsigned accessible=0;
    for(unsigned i=0;i<3;i++) {
        WCHAR buf[64]={0}; unsigned before=changes;
        if(!SetWindowTextW(field,labels[i])||!GetWindowTextW(field,buf,64)
           ||wcscmp(buf,labels[i])||changes<=before) return 6;
        int msaa=read_value(field,labels[i]); accessible+=msaa;
        EnableWindow(button,FALSE); SendMessageW(button,BM_CLICK,0,0);
        if(applied!=i) return 7;
        EnableWindow(button,TRUE); SendMessageW(button,BM_CLICK,0,0);
        if(applied!=i+1) return 8;
        printf("owned sample=%u edit=pass change=pass disabled_guard=pass apply=pass msaa_role_value=%s\n",
               i,msaa?"pass":"unconfirmed");
    }
    DestroyWindow(w); OleUninitialize();
    printf("owned total=3 msaa_confirmed=%u\n",accessible);
    return accessible==3 ? 0 : 9;
}
