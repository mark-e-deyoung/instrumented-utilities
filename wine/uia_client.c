/* UIA runtime client v2 — compiled against mingw-w64's UIAutomationClient
 * headers and run under Wine. Measures Wine's UIA *runtime* directly over
 * COM, with no typelib involvement. v2 adds: unbuffered stdout (crash
 * localization), an HRESULT check + stage marker at every step, and three
 * routes to the element tree (ControlViewWalker, RawViewWalker,
 * FindAll/TrueCondition) recorded separately, because run 5 obtained the
 * root element (L6a PASS) and then faulted in the client during the walk
 * — prime suspect an unchecked NULL ControlViewWalker.
 * Emits one JSON object on stdout.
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
    if (el && SUCCEEDED(el->lpVtbl->get_CurrentName(el, &b)) && b) {
        json_escape(b, buf, sizeof(buf));
        SysFreeString(b);
    }
    return buf;
}

static int ctype_of(IUIAutomationElement *el) {
    CONTROLTYPEID ct = 0;
    if (el) el->lpVtbl->get_CurrentControlType(el, &ct);
    return (int)ct;
}

static char *class_of(IUIAutomationElement *el) {
    static char buf[512];
    BSTR b = NULL;
    buf[0] = 0;
    if (el && SUCCEEDED(el->lpVtbl->get_CurrentClassName(el, &b)) && b) {
        json_escape(b, buf, sizeof(buf));
        SysFreeString(b);
    }
    return buf;
}

typedef struct { long count; long named; long maxdepth; int capped; } Census;

static void census_walk(IUIAutomationTreeWalker *walker,
                        IUIAutomationElement *el, long depth, Census *c) {
    if (!walker || !el) return;
    if (c->count > 20000) { c->capped = 1; return; }
    c->count++;
    if (depth > c->maxdepth) c->maxdepth = depth;
    if (name_of(el)[0]) c->named++;
    IUIAutomationElement *child = NULL;
    if (SUCCEEDED(walker->lpVtbl->GetFirstChildElement(walker, el, &child))) {
        while (child) {
            census_walk(walker, child, depth + 1, c);
            IUIAutomationElement *next = NULL;
            HRESULT hr = walker->lpVtbl->GetNextSiblingElement(walker, child, &next);
            child->lpVtbl->Release(child);
            if (FAILED(hr)) break;
            child = next;
        }
    }
}

static IUIAutomationElement *find_child_window(IUIAutomationTreeWalker *walker,
                        IUIAutomationElement *root) {
    IUIAutomationElement *child = NULL;
    if (FAILED(walker->lpVtbl->GetFirstChildElement(walker, root, &child)))
        return NULL;
    while (child) {
        const char *nm = name_of(child);
        const char *cl = class_of(child);
        if (strstr(nm, "Notepad") || strcmp(cl, "Notepad") == 0) return child;
        IUIAutomationElement *next = NULL;
        HRESULT hr = walker->lpVtbl->GetNextSiblingElement(walker, child, &next);
        child->lpVtbl->Release(child);
        if (FAILED(hr)) break;
        child = next;
    }
    return NULL;
}

static IUIAutomationElement *find_first_by_ctype(IUIAutomationTreeWalker *walker,
                        IUIAutomationElement *root, int want) {
    if (!root) return NULL;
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

static IUIAutomation *g_auto = NULL;
static IUIAutomationTreeWalker *g_walker = NULL;   /* first working walker */
static const char *g_route = "none";

static int try_walker(const char *prop, IUIAutomationTreeWalker **out) {
    /* prop: "control" or "raw" */
    IUIAutomationTreeWalker *w = NULL;
    HRESULT hr;
    if (strcmp(prop, "control") == 0)
        hr = g_auto->lpVtbl->get_ControlViewWalker(g_auto, &w);
    else
        hr = g_auto->lpVtbl->get_RawViewWalker(g_auto, &w);
    printf("\"walker_%s\": {\"hresult\": \"0x%08lx\", \"walker_null\": %s},\n",
           prop, (unsigned long)hr, (w ? "false" : "true"));
    if (SUCCEEDED(hr) && w) { *out = w; return 1; }
    if (w) w->lpVtbl->Release(w);
    return 0;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    HRESULT hr;
    printf("{\n");
    hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) {
        printf("\"L6a\": {\"status\": \"FAIL\", \"stage\": \"CoInitializeEx\", \"hresult\": \"0x%08lx\"}\n}\n", (unsigned long)hr);
        return 0;
    }
    hr = CoCreateInstance(&CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER,
                          &IID_IUIAutomation, (void **)&g_auto);
    if (FAILED(hr) || !g_auto) {
        printf("\"L6a\": {\"status\": \"FAIL\", \"stage\": \"CoCreateInstance(CUIAutomation)\", \"hresult\": \"0x%08lx\"}\n}\n", (unsigned long)hr);
        return 0;
    }
    IUIAutomationElement *root = NULL;
    hr = g_auto->lpVtbl->GetRootElement(g_auto, &root);
    if (FAILED(hr) || !root) {
        printf("\"L6a\": {\"status\": \"FAIL\", \"stage\": \"GetRootElement\", \"hresult\": \"0x%08lx\"}\n}\n", (unsigned long)hr);
        return 0;
    }
    printf("\"L6a\": {\"status\": \"PASS\", \"root_name\": \"%s\", \"root_control_type\": %d},\n",
           name_of(root), ctype_of(root));

    /* Route A/B: tree walkers. */
    IUIAutomationTreeWalker *cw = NULL, *rw = NULL;
    int have_cw = try_walker("control", &cw);
    int have_rw = try_walker("raw", &rw);
    if (have_cw) { g_walker = cw; g_route = "ControlViewWalker"; }
    else if (have_rw) { g_walker = rw; g_route = "RawViewWalker"; }

    if (g_walker) {
        Census rc = {0, 0, 0, 0};
        census_walk(g_walker, root, 0, &rc);
        printf("\"L6b\": {\"status\": \"PASS\", \"route\": \"%s\", \"elements\": %ld, \"named\": %ld, \"max_depth\": %ld, \"capped\": %s},\n",
               g_route, rc.count, rc.named, rc.maxdepth, rc.capped ? "true" : "false");

        IUIAutomationElement *notepad = find_child_window(g_walker, root);
        if (!notepad) {
            printf("\"L6c\": {\"status\": \"FAIL\", \"stage\": \"find_notepad_window\", \"route\": \"%s\"}\n}\n", g_route);
            return 0;
        }
        Census nc = {0, 0, 0, 0};
        census_walk(g_walker, notepad, 0, &nc);
        printf("\"L6c_census\": {\"status\": \"PASS\", \"window_name\": \"%s\", \"window_class\": \"%s\", "
               "\"elements\": %ld, \"named\": %ld, \"max_depth\": %ld},\n",
               name_of(notepad), class_of(notepad), nc.count, nc.named, nc.maxdepth);

        int used_ctype = 50004; /* UIA_EditControlTypeId */
        IUIAutomationElement *edit = find_first_by_ctype(g_walker, notepad, used_ctype);
        if (!edit) { used_ctype = 50030; edit = find_first_by_ctype(g_walker, notepad, used_ctype); }
        if (!edit) {
            printf("\"L6c\": {\"status\": \"FAIL\", \"stage\": \"find_edit_element\", \"route\": \"%s\"}\n}\n", g_route);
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
        int match = strcmp(after_u, "uia-marker-wine11") == 0;
        printf("\"L6c\": {\"status\": \"%s\", \"edit_control_type\": %d, \"value_before\": \"%s\", \"value_after\": \"%s\", \"readback_match\": %s}\n}\n",
               match ? "PASS" : "FAIL", used_ctype, before_u, after_u, match ? "true" : "false");
        return 0;
    }

    /* Route C: FindAll with a TrueCondition, children of the root. */
    IUIAutomationCondition *cond = NULL;
    hr = g_auto->lpVtbl->CreateTrueCondition(g_auto, &cond);
    if (FAILED(hr) || !cond) {
        printf("\"L6b\": {\"status\": \"FAIL\", \"stage\": \"CreateTrueCondition\", \"hresult\": \"0x%08lx\"}\n}\n", (unsigned long)hr);
        return 0;
    }
    IUIAutomationElementArray *arr = NULL;
    hr = root->lpVtbl->FindAll(root, TreeScope_Children, cond, &arr);
    if (FAILED(hr) || !arr) {
        printf("\"L6b\": {\"status\": \"FAIL\", \"stage\": \"FindAll(Children)\", \"hresult\": \"0x%08lx\", \"array_null\": %s},\n",
               (unsigned long)hr, arr ? "false" : "true");
    } else {
        int len = 0;
        arr->lpVtbl->get_Length(arr, &len);
        printf("\"L6b\": {\"status\": \"PASS\", \"route\": \"FindAll-Children\", \"top_level_windows\": %d},\n", len);
        arr->lpVtbl->Release(arr);
    }

    /* L6d: the last standard entry routes — ElementFromHandle on the
     * Notepad HWND, descendants FindAll on root and on that element, and
     * GetFocusedElement. Each recorded with its raw HRESULT so the
     * implemented/unimplemented boundary is exact. */
    HWND hwnd = FindWindowA("Notepad", NULL);
    printf("\"L6d_findwindow\": {\"hwnd_found\": %s},\n", hwnd ? "true" : "false");
    IUIAutomationElement *np = NULL;
    if (hwnd) {
        hr = g_auto->lpVtbl->ElementFromHandle(g_auto, (UIA_HWND)hwnd, &np);
        printf("\"L6d_elementfromhandle\": {\"hresult\": \"0x%08lx\", \"element_null\": %s",
               (unsigned long)hr, np ? "false" : "true");
        if (SUCCEEDED(hr) && np) {
            printf(", \"name\": \"%s\", \"class\": \"%s\", \"control_type\": %d",
                   name_of(np), class_of(np), ctype_of(np));
        }
        printf("},\n");
    }
    IUIAutomationElementArray *darr = NULL;
    hr = root->lpVtbl->FindAll(root, TreeScope_Descendants, cond, &darr);
    int dlen = -1;
    if (SUCCEEDED(hr) && darr) { darr->lpVtbl->get_Length(darr, &dlen); }
    printf("\"L6d_findall_descendants_root\": {\"hresult\": \"0x%08lx\", \"array_null\": %s, \"length\": %d},\n",
           (unsigned long)hr, darr ? "false" : "true", dlen);
    if (np) {
        IUIAutomationElementArray *narr = NULL;
        HRESULT hr2 = np->lpVtbl->FindAll(np, TreeScope_Descendants, cond, &narr);
        int nlen = -1;
        if (SUCCEEDED(hr2) && narr) { narr->lpVtbl->get_Length(narr, &nlen); }
        printf("\"L6d_findall_descendants_notepad\": {\"hresult\": \"0x%08lx\", \"array_null\": %s, \"length\": %d},\n",
               (unsigned long)hr2, narr ? "false" : "true", nlen);
    }
    IUIAutomationElement *focused = NULL;
    hr = g_auto->lpVtbl->GetFocusedElement(g_auto, &focused);
    printf("\"L6d_getfocusedelement\": {\"hresult\": \"0x%08lx\", \"element_null\": %s}\n}\n",
           (unsigned long)hr, focused ? "false" : "true");
    return 0;
}
