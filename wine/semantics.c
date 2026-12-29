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
static int local_sample(void) {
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

/* Owned process only. Sequence and prior retirement are checked on both
   sides of a bounded read. Numeric handles can be reused between epochs. */
struct notice { HWND window; DWORD epoch; };
static int current(const PROCESS_INFORMATION *pi, const struct notice *note,
                   DWORD expected, HWND previous) {
    DWORD pid=0;
    return expected < 3 && note->epoch==expected && note->window &&
           note->window!=previous && (!previous || !IsWindow(previous)) &&
           WaitForSingleObject(pi->hProcess,0)==WAIT_TIMEOUT &&
           GetWindowThreadProcessId(note->window,&pid)==pi->dwThreadId &&
           pid==pi->dwProcessId;
}
static int read_notice(HANDLE pipe,HANDLE child,struct notice *note,ULONGLONG until) {
    while(GetTickCount64()<until) {
        DWORD available=0, got=0;
        if(WaitForSingleObject(child,0)!=WAIT_TIMEOUT ||
           !PeekNamedPipe(pipe,NULL,0,NULL,&available,NULL)) return 0;
        if(available>=sizeof(*note))
            return available==sizeof(*note) &&
                   ReadFile(pipe,note,sizeof(*note),&got,NULL) && got==sizeof(*note);
        Sleep(5);
    }
    return 0;
}
/* An anonymous pipe carries only handles for this test's own child. */
static int child_view(void) {
    if(FAILED(OleInitialize(NULL))) return 10;
    WNDCLASSW cls={0}; cls.hInstance=GetModuleHandleW(NULL);
    cls.lpfnWndProc=view; cls.lpszClassName=L"ChildSample";
    if(!RegisterClassW(&cls)) return 11;
    HWND w=CreateWindowW(cls.lpszClassName,L"Private test",WS_OVERLAPPEDWINDOW,
        20,20,440,200,NULL,NULL,cls.hInstance,NULL);
    if(!w) return 12;
    ShowWindow(w,SW_SHOW);
    const WCHAR *labels[]={L"Apply",L"\x00dc" L"bernehmen",L"\x0e15\x0e01\x0e25\x0e07"};
    HANDLE output=GetStdHandle(STD_OUTPUT_HANDLE);
    for(unsigned i=0;i<3;i++) {
        HWND prior=field;
        field=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_READONLY,
            10,10,360,35,w,(HMENU)101,cls.hInstance,NULL);
        if(!field||field==prior) return 13;
        if(prior) DestroyWindow(prior);
        Sleep(100);
        if(!SetWindowTextW(field,labels[i])) return 14;
        DWORD n=0;
        struct notice note;
        ZeroMemory(&note,sizeof(note));
        note.window=field; note.epoch=i;
        if(!WriteFile(output,&note,sizeof(note),&n,NULL)||n!=sizeof(note)) return 15;
        MSG msg;
        for(;;) {
            if(GetMessageW(&msg,NULL,0,0)<=0) return 16;
            if(msg.hwnd==NULL&&msg.message==WM_APP+1&&msg.wParam==i) break;
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    DestroyWindow(w); OleUninitialize();
    return 0;
}
int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"--child")) return child_view();
    if(argc!=1) return 17;
    int rc=local_sample(); if(rc) return rc;
    if(FAILED(OleInitialize(NULL))) return 18;
    SECURITY_ATTRIBUTES sa={sizeof(sa),NULL,TRUE};
    HANDLE in,out;
    if(!CreatePipe(&in,&out,&sa,0)||!SetHandleInformation(in,HANDLE_FLAG_INHERIT,0)) return 19;
    WCHAR path[MAX_PATH],cmd[]=L"sample.exe --child";
    DWORD size=GetModuleFileNameW(NULL,path,MAX_PATH);
    if(!size||size>=MAX_PATH) return 20;
    STARTUPINFOW si={0}; PROCESS_INFORMATION pi={0};
    si.cb=sizeof(si); si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdOutput=out; si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
    si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    if(!CreateProcessW(path,cmd,NULL,NULL,TRUE,0,NULL,NULL,&si,&pi)) return 21;
    CloseHandle(out);
    const WCHAR *labels[]={L"Apply",L"\x00dc" L"bernehmen",L"\x0e15\x0e01\x0e25\x0e07"};
    HWND prior=NULL;
    struct notice previous={0};
    for(unsigned i=0;i<3;i++) {
        struct notice note={0};
        ULONGLONG until=GetTickCount64()+10000;
        if(!read_notice(in,pi.hProcess,&note,until)||!current(&pi,&note,i,prior)) {rc=22; break;}
        if(i && current(&pi,&previous,i,NULL)) {rc=27; break;}
        struct notice wrong_epoch=note;
        wrong_epoch.epoch=i+1;
        if(current(&pi,&wrong_epoch,i,prior)) {rc=28; break;}
        HWND h=note.window;
        int ok=read_value(h,labels[i]);
        if(GetTickCount64()>=until||!current(&pi,&note,i,prior)) {rc=29; break;}
        previous=note;
        printf("guard sample=%u current=pass future_denied=1 stale_denied=%u\n",i,i!=0);
        printf("child sample=%u owner=pass prior_retired=%d msaa_match=%d\n",i,prior!=NULL,ok);
        if(!ok) rc=23;
        if(!PostThreadMessageW(pi.dwThreadId,WM_APP+1,i,0)){rc=24;break;}
        prior=h;
    }
    DWORD code=0;
    if(WaitForSingleObject(pi.hProcess,5000)!=WAIT_OBJECT_0){
        TerminateProcess(pi.hProcess,25); WaitForSingleObject(pi.hProcess,5000);rc=25;
    } else if(!GetExitCodeProcess(pi.hProcess,&code)||code!=0) rc=26;
    CloseHandle(in); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); OleUninitialize();
    return rc;
}
