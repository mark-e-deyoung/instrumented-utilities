/* Synthetic self-test only. All handles are created and destroyed here. */
#define COBJMACROS
#define UNICODE
#include <windows.h>
#include <oleacc.h>
#include <uiautomation.h>
#include <stdio.h>
static HWND button, field;
static unsigned applied, changes;
static LRESULT CALLBACK view(HWND w,UINT m,WPARAM a,LPARAM b) {
    if(m==WM_COMMAND && b && (HWND)b==field && HIWORD(a)==EN_CHANGE) changes++;
    if(m==WM_COMMAND && b && (HWND)b==button && HIWORD(a)==BN_CLICKED && IsWindowEnabled(button)) applied++;
    return DefWindowProcW(w,m,a,b);
}
static void inspect_control(HWND h,const WCHAR *want) {
    IUIAutomation *client=NULL;
    IUIAutomationElement *el=NULL;
    VARIANT value={0};
    CONTROLTYPEID type=0;
    HRESULT c=CoCreateInstance(&CLSID_CUIAutomation,NULL,CLSCTX_INPROC_SERVER,&IID_IUIAutomation,(void**)&client);
    HRESULT e=E_PENDING,t=E_PENDING,v=E_PENDING;
    if(SUCCEEDED(c)&&client) e=client->lpVtbl->ElementFromHandle(client,(UIA_HWND)h,&el);
    if(SUCCEEDED(e)&&el) {
        t=el->lpVtbl->get_CurrentControlType(el,&type);
        v=el->lpVtbl->GetCurrentPropertyValue(el,UIA_ValueValuePropertyId,&value);
    }
    printf("UIA create=%08lx element=%08lx present=%d type_hr=%08lx type=%d value_hr=%08lx vt=%u match=%d\n",
       c,e,el!=NULL,t,type,v,(unsigned)value.vt,
       SUCCEEDED(v)&&value.vt==VT_BSTR&&value.bstrVal&&wcscmp(value.bstrVal,want)==0);
    VariantClear(&value);
    if(SUCCEEDED(e)&&el) {
        for(int i=0;i<2;i++) {
            VARIANT extra={0};
            HRESULT hr=el->lpVtbl->GetCurrentPropertyValueEx(el,i?UIA_ValueValuePropertyId:UIA_ControlTypePropertyId,TRUE,&extra);
            int match=i?(extra.vt==VT_BSTR&&extra.bstrVal&&wcscmp(extra.bstrVal,want)==0)
                       :(extra.vt==VT_I4&&extra.lVal==50004);
            printf("extended property=%s hr=%08lx vt=%u match=%d\n", i?"value":"control_type",hr,(unsigned)extra.vt,SUCCEEDED(hr)&&match);
            VariantClear(&extra);
        }
    }
    if(el) el->lpVtbl->Release(el);
    if(client) client->lpVtbl->Release(client);
}
static int read_value(HWND h,const WCHAR *want) {
    IAccessible *acc=NULL;
    HRESULT hr=AccessibleObjectFromWindow(h,OBJID_CLIENT,&IID_IAccessible,(void**)&acc);
    printf("MSAA object=%08lx present=%d\n",hr,acc!=NULL);
    if(FAILED(hr)||!acc) return 0;
    VARIANT child={0}, role={0};
    child.vt=VT_I4; child.lVal=CHILDID_SELF;
    BSTR val=NULL;
    HRESULT r=IAccessible_get_accRole(acc,child,&role);
    HRESULT v=IAccessible_get_accValue(acc,child,&val);
    int ok=SUCCEEDED(r)&&role.vt==VT_I4&&role.lVal==ROLE_SYSTEM_TEXT&&
        SUCCEEDED(v)&&val&&wcscmp(val,want)==0;
    printf("MSAA role_hr=%08lx vt=%u role=%ld value_hr=%08lx present=%d match=%d\n",
           r,(unsigned)role.vt,role.vt==VT_I4?role.lVal:-1L,v,val!=NULL,
           SUCCEEDED(v)&&val&&wcscmp(val,want)==0);
    VariantClear(&role); SysFreeString(val); IAccessible_Release(acc);
    return ok;
}
int main(void) {
    setvbuf(stdout,NULL,_IONBF,0);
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
        inspect_control(field,labels[i]);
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
    return 0;
}
