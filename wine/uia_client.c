/* UIA runtime client — compiled against mingw-w64's UIAutomationClient
 * headers (an independent transcription of the Windows SDK contract) and
 * run under Wine. Measures Wine's UIA *runtime* directly over COM, with no
 * typelib involvement: CLSID_CUIAutomation creation, root element, tree
 * census (same shape as the other censuses: elements / named / max depth),
 * and a ValuePattern set-value with readback on Notepad's edit element.
 * Emits one JSON object on stdout. Layer keys: L6a create+root,
 * L6b root census, L6c notepad census + action.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <uiautomation.h>

static void json_escape(const wchar_t *w, char *out, size_t outsz) {
    char tmp[1024];
    if (!w) { snprintf(out, outsz, ""); return; }
    WideCharToMultiByte(CP_UTF8, 0, w, -1, tmp, sizeof(tmp), NULL, NULL);
    size_t o = 0;
    for (size_t i = 0; tmp[i] && o + 2 < outsz; i++) {
        if (tmp[i] == '"' || tmp[i] == '\\') { out[o++] = '\\'; out[o++] = tmp[i]; }
        else if ((unsigned char)tmp[i] < 0x20) { o += snprintf(out + o, outsz - o, "\\u%04x", tmp[i]); }
        else out[o++] = tmp[i];
    }
    out[o] = 0;
}

static char *name_of(IUIAutomationElement *el) {
    static char buf[1024];
    BSTR b = NULL;
    buf[0] = 0;
    if (SUCCEEDED(el->lpVtbl->get_CurrentName(el, &b)) && b) {
        json_escape(b, buf, sizeof(buf));
        SysFreeString(b);
    }
    return buf;
}

static int ctype_of(IUIAutomationElement *el) {
    CONTROLTYPEID ct = 0;
    el->lpVtbl->get_CurrentControlType(el, &ct);
    return (int)ct;
}

static char *class_of(IUIAutomationElement *el) {
    static char buf[512];
    BSTR b = NULL;
    buf[0] = 0;
    if (SUCCEEDED(el->lpVtbl->get_CurrentClassName(el, &b)) && b) {
        json_escape(b, buf, sizeof(buf));
        SysFreeString(b);
    }
    return buf;
}

typedef struct { long count; long named; long maxdepth; int capped; } Census;

static void census_walk(IUIAutomation *auto_, IUIAutomationTreeWalker *walker,
                        IUIAutomationElement *el, long depth, Census *c) {
    if (c->count > 20000) { c->capped = 1; return; }
    c->count++;
    if (depth > c->maxdepth) c->maxdepth = depth;
    if (name_of(el)[0]) c->named++;
    IUIAutomationElement *child = NULL;
    if (SUCCEEDED(walker->lpVtbl->GetFirstChildElement(walker, el, &child))) {
        while (child) {
            census_walk(auto_, walker, child, depth + 1, c);
            IUIAutomationElement *next = NULL;
            HRESULT hr = walker->lpVtbl->GetNextSiblingElement(walker, child, &next);
            child->lpVtbl->Release(child);
            if (FAILED(hr)) break;
            child = next;
        }
    }
}

static IUIAutomationElement *find_first_by_ctype(IUIAutomationTreeWalker *walker,
                        IUIAutomationElement *root, int want) {
    if (ctype_of(root) == want) { root->lpVtbl->AddRef(root); return root; }
    IUIAutomationElement *child = NULL;
    if (SUCCEEDED(walker->lpVtbl->GetFirstChildElement(walker, root, &child))) {
        while (child) {
            IUIAutomationElement *hit = find_first_by_ctype(walker, child, want);
            IUIAutomationElement *next = NULL;
            HRESULT hr = walker->lpVtbl->GetNextSiblingElement(walker, child, &next);
            child->lpVtbl->Release(child);
            if (hit) { if (next) next->lpVtbl->Release(next); return hit; }
            if (FAILED(hr)) break;
            child = next;
        }
    }
    return NULL;
}

int main(void) {
    HRESULT hr;
    printf("{\n");
    hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) {
        printf("\"L6a\": {\"status\": \"FAIL\", \"stage\": \"CoInitializeEx\", \"hresult\": \"0x%08lx\"}\n}\n", (unsigned long)hr);
        return 0;
    }
    IUIAutomation *auto_ = NULL;
    hr = CoCreateInstance(&CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER,
                          &IID_IUIAutomation, (void **)&auto_);
    if (FAILED(hr) || !auto_) {
        printf("\"L6a\": {\"status\": \"FAIL\", \"stage\": \"CoCreateInstance(CUIAutomation)\", \"hresult\": \"0x%08lx\"}\n}\n", (unsigned long)hr);
        return 0;
    }
    IUIAutomationElement *root = NULL;
    hr = auto_->lpVtbl->GetRootElement(auto_, &root);
    if (FAILED(hr) || !root) {
        printf("\"L6a\": {\"status\": \"FAIL\", \"stage\": \"GetRootElement\", \"hresult\": \"0x%08lx\"}\n}\n", (unsigned long)hr);
        return 0;
    }
    printf("\"L6a\": {\"status\": \"PASS\", \"root_name\": \"%s\", \"root_control_type\": %d},\n",
           name_of(root), ctype_of(root));

    IUIAutomationTreeWalker *walker = NULL;
    auto_->lpVtbl->get_ControlViewWalker(auto_, &walker);

    Census rc = {0, 0, 0, 0};
    census_walk(auto_, walker, root, 0, &rc);
    printf("\"L6b\": {\"status\": \"PASS\", \"elements\": %ld, \"named\": %ld, \"max_depth\": %ld, \"capped\": %s},\n",
           rc.count, rc.named, rc.maxdepth, rc.capped ? "true" : "false");

    /* Locate Notepad among root children. */
    IUIAutomationElement *notepad = NULL;
    IUIAutomationElement *child = NULL;
    if (SUCCEEDED(walker->lpVtbl->GetFirstChildElement(walker, root, &child))) {
        while (child) {
            const char *nm = name_of(child);
            const char *cl = class_of(child);
            if (strstr(nm, "Notepad") || strcmp(cl, "Notepad") == 0) { notepad = child; break; }
            IUIAutomationElement *next = NULL;
            HRESULT hr2 = walker->lpVtbl->GetNextSiblingElement(walker, child, &next);
            child->lpVtbl->Release(child);
            if (FAILED(hr2)) break;
            child = next;
        }
    }
    if (!notepad) {
        printf("\"L6c\": {\"status\": \"FAIL\", \"stage\": \"find_notepad_window\"}\n}\n");
        return 0;
    }
    Census nc = {0, 0, 0, 0};
    census_walk(auto_, walker, notepad, 0, &nc);
    printf("\"L6c_census\": {\"status\": \"PASS\", \"window_name\": \"%s\", \"window_class\": \"%s\", "
           "\"elements\": %ld, \"named\": %ld, \"max_depth\": %ld},\n",
           name_of(notepad), class_of(notepad), nc.count, nc.named, nc.maxdepth);

    int used_ctype = 50004; /* UIA_EditControlTypeId */
    IUIAutomationElement *edit = find_first_by_ctype(walker, notepad, used_ctype);
    if (!edit) { used_ctype = 50030; edit = find_first_by_ctype(walker, notepad, used_ctype); }
    if (!edit) {
        printf("\"L6c\": {\"status\": \"FAIL\", \"stage\": \"find_edit_element\"}\n}\n");
        return 0;
    }
    IUnknown *pat = NULL;
    hr = edit->lpVtbl->GetCurrentPatternAs(edit, UIA_ValuePatternId, &IID_IUIAutomationValuePattern, (void **)&pat);
    if (FAILED(hr) || !pat) {
        printf("\"L6c\": {\"status\": \"FAIL\", \"stage\": \"GetCurrentPatternAs(ValuePattern)\", \"hresult\": \"0x%08lx\", \"edit_control_type\": %d}\n}\n",
               (unsigned long)hr, used_ctype);
        return 0;
    }
    IUIAutomationValuePattern *val = (IUIAutomationValuePattern *)pat;
    BSTR before = NULL, after = NULL;
    val->lpVtbl->get_CurrentValue(val, &before);
    char before_u[512] = "";
    if (before) { json_escape(before, before_u, sizeof(before_u)); SysFreeString(before); }
    hr = val->lpVtbl->SetValue(val, L"uia-marker-wine11");
    if (FAILED(hr)) {
        printf("\"L6c\": {\"status\": \"FAIL\", \"stage\": \"ValuePattern.SetValue\", \"hresult\": \"0x%08lx\"}\n}\n", (unsigned long)hr);
        return 0;
    }
    val->lpVtbl->get_CurrentValue(val, &after);
    char after_u[512] = "";
    if (after) { json_escape(after, after_u, sizeof(after_u)); SysFreeString(after); }
    printf("\"L6c\": {\"status\": \"%s\", \"edit_control_type\": %d, \"value_before\": \"%s\", \"value_after\": \"%s\", \"readback_match\": %s}\n}\n",
           strcmp(after_u, "uia-marker-wine11") == 0 ? "PASS" : "FAIL",
           used_ctype, before_u, after_u,
           strcmp(after_u, "uia-marker-wine11") == 0 ? "true" : "false");
    return 0;
}
