# UIA census probe — runs under Windows Python inside Wine.
# Layered so a failure at one layer never hides the layers below it:
#   L0  comtypes typelib generation for UIAutomationCore.dll
#       (the exact operation recorded as failing on Wine 10.0)
#   L1  pywinauto uia backend initialization
#   L2  UIA census of the desktop root
#   L3  UIA census of a substantive application window (Wine Notepad)
#   L4  one semantic action (set-value) with readback, if the tree exists
# Output: one JSON document. Verdicts are computed by the reader, not here;
# this script only records what it observed.
import json
import sys
import traceback

OUT = sys.argv[1] if len(sys.argv) > 1 else "results.json"

report = {"subject": {}, "layers": {}}


def record(name, fn):
    try:
        val = fn()
        entry = {"status": "PASS"}
        if isinstance(val, dict):
            entry.update(val)
        report["layers"][name] = entry
        return val
    except Exception as exc:  # noqa: BLE001 - verbatim error is the evidence
        report["layers"][name] = {
            "status": "FAIL",
            "error_type": type(exc).__name__,
            "error": str(exc),
            "traceback": traceback.format_exc(),
        }
        return None


def census(root_wrapper, max_nodes=20000):
    """Same census shape as the RDTE censuses: elements / named / max depth."""
    count = 0
    named = 0
    max_depth = 0
    capped = False
    stack = [(root_wrapper, 0)]
    while stack:
        el, depth = stack.pop()
        count += 1
        if count > max_nodes:
            capped = True
            break
        if depth > max_depth:
            max_depth = depth
        try:
            name = el.element_info.name
        except Exception:
            name = ""
        if name:
            named += 1
        try:
            children = el.children()
        except Exception:
            children = []
        for child in children:
            stack.append((child, depth + 1))
    return {
        "elements": count,
        "named": named,
        "max_depth": max_depth,
        "capped": capped,
    }


import platform

report["subject"]["python"] = sys.version
report["subject"]["platform"] = platform.platform()

# --- L0a: does UIAutomationCore.dll exist in the prefix? --------------------
def l0a():
    import os

    paths = [
        r"C:\Windows\System32\UIAutomationCore.dll",
        r"C:\Windows\SysWOW64\UIAutomationCore.dll",
    ]
    return {p: os.path.exists(p) for p in paths}


record("L0a_uiautomationcore_dll_presence", l0a)

# --- L0: comtypes typelib generation for UIAutomationCore -------------------
def l0():
    import comtypes
    import comtypes.client

    report["subject"]["comtypes"] = getattr(comtypes, "__version__", "unknown")
    mod = comtypes.client.GetModule("UIAutomationCore.dll")
    return {"module": str(getattr(mod, "__name__", type(mod)))}


record("L0_comtypes_typelib_uiautomationcore", l0)

# --- L0b: same, by full path (localizes a bare-name resolution failure) -----
def l0b():
    import comtypes
    import comtypes.client

    mod = comtypes.client.GetModule(r"C:\Windows\System32\UIAutomationCore.dll")
    return {"module": str(getattr(mod, "__name__", type(mod)))}


record("L0b_comtypes_typelib_fullpath", l0b)

# --- L1: pywinauto uia backend init -----------------------------------------
state = {}


def l1():
    import pywinauto
    from pywinauto import Desktop

    report["subject"]["pywinauto"] = pywinauto.__version__
    desktop = Desktop(backend="uia")
    state["desktop"] = desktop
    return {"backend": "uia"}


record("L1_pywinauto_uia_backend_init", l1)

if "desktop" in state:
    desktop = state["desktop"]

    # --- L2: desktop root census -------------------------------------------
    def l2():
        from pywinauto.controls.uiawrapper import UIAWrapper
        from pywinauto.uia_defines import IUIA

        root = UIAWrapper(IUIA().root_element)
        result = census(root)
        tops = desktop.windows()
        result["top_level_windows"] = len(tops)
        result["top_level_titles"] = [
            (w.element_info.name or "") for w in tops
        ]
        return result

    record("L2_desktop_root_census", l2)

    # --- L3: Notepad window census ------------------------------------------
    def find_notepad():
        for w in desktop.windows():
            cls = w.element_info.class_name or ""
            title = w.element_info.name or ""
            if cls == "Notepad" or "Notepad" in title:
                return w
        return None

    def l3():
        w = find_notepad()
        if w is None:
            raise LookupError("no Notepad window in top-level window list")
        state["notepad"] = w
        result = census(w)
        result["window_title"] = w.element_info.name
        result["window_class"] = w.element_info.class_name
        return result

    record("L3_notepad_census", l3)

    # --- L4: semantic action with readback ----------------------------------
    def l4():
        if "notepad" not in state:
            raise LookupError("L3 did not produce a Notepad window")
        w = state["notepad"]
        edits = [
            d
            for d in w.descendants()
            if (d.element_info.control_type or "") == "Edit"
            or (d.element_info.class_name or "") == "Edit"
        ]
        if not edits:
            raise LookupError("no Edit element in Notepad tree")
        edit = edits[0]
        info = {"patterns": {}}
        for pat in ("iface_value", "iface_invoke", "iface_legacy_iaccessible"):
            try:
                getattr(edit, pat)
                info["patterns"][pat] = True
            except Exception:
                info["patterns"][pat] = False
        marker = "uia-marker-wine11"
        try:
            before = edit.iface_value.CurrentValue
        except Exception:
            before = None
        info["value_before"] = before
        edit.iface_value.SetValue(marker)
        after = edit.iface_value.CurrentValue
        info["value_after"] = after
        info["readback_match"] = after == marker
        if not info["readback_match"]:
            raise AssertionError(
                "set-value readback mismatch: %r != %r" % (after, marker)
            )
        return info

    record("L4_set_value_readback", l4)

with open(OUT, "w", encoding="utf-8") as fh:
    json.dump(report, fh, indent=2)
print(json.dumps(report, indent=2))
