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

# --- L0c: localize the bare-name failure ------------------------------------
def l0c():
    import winreg

    import comtypes.typeinfo as typeinfo
    from comtypes.tools import tlbparser

    out = {}
    # Bare-name load on its own: did LoadTypeLibEx itself succeed?
    tlib = typeinfo.LoadTypeLibEx("UIAutomationCore.dll")
    out["bare_name_LoadTypeLibEx"] = "loaded"
    out["lib_name"] = tlib.GetDocumentation(-1)[0]
    attr = tlib.GetLibAttr()
    out["libid"] = str(attr.guid)
    out["lib_version"] = "%d.%d" % (attr.wMajorVerNum, attr.wMinorVerNum)
    # The registry filename lookup comtypes performs after a successful load:
    out["get_tlib_filename_result"] = tlbparser.get_tlib_filename(tlib)
    # Dump the registered TypeLib win64 path for this libid, verbatim.
    entries = {}
    try:
        root = winreg.OpenKey(
            winreg.HKEY_CLASSES_ROOT, r"TypeLib\%s" % out["libid"]
        )
        i = 0
        while True:
            try:
                ver = winreg.EnumKey(root, i)
            except OSError:
                break
            i += 1
            try:
                k = winreg.OpenKey(root, ver + r"\0\win64")
                entries[ver] = winreg.QueryValue(k, None)
            except OSError as exc:
                entries[ver] = "win64 subkey: %s" % exc
    except OSError as exc:
        entries["error"] = str(exc)
    out["registry_typelib_win64_paths"] = entries
    return out


record("L0c_bare_name_failure_localization", l0c)

# --- L1: pywinauto uia backend init (as shipped) ----------------------------
state = {}


def l1():
    import pywinauto
    from pywinauto import Desktop

    report["subject"]["pywinauto"] = pywinauto.__version__
    desktop = Desktop(backend="uia")
    state["desktop"] = desktop
    state["desktop_via"] = "L1_as_shipped"
    return {"backend": "uia"}


record("L1_pywinauto_uia_backend_init", l1)

# --- L1w: backend init with the comtypes registry-lookup worked around -----
# In-process probe instrumentation only (nothing on disk changes): comtypes'
# bare-name GetModule loads the typelib successfully, then asserts on a
# registry-returned filename that fails os.path.exists under Wine (see L0c).
# Substituting the true path for that one lookup lets the probe go on to
# measure Wine's UIA *runtime* (providers, tree, patterns) separately from
# the client-library quirk. L1 above remains the as-shipped verdict.
def l1w():
    import comtypes.client._generate as gen
    import comtypes.tools.tlbparser as tlbparser

    true_path = r"C:\Windows\System32\UIAutomationCore.dll"
    patched = []
    if hasattr(tlbparser, "get_tlib_filename"):
        tlbparser.get_tlib_filename = lambda tlib: true_path
        patched.append("comtypes.tools.tlbparser.get_tlib_filename")
    if hasattr(gen, "get_tlib_filename"):
        gen.get_tlib_filename = lambda tlib: true_path
        patched.append("comtypes.client._generate.get_tlib_filename")

    import pywinauto
    from pywinauto import Desktop

    report["subject"]["pywinauto"] = pywinauto.__version__
    desktop = Desktop(backend="uia")
    state["desktop"] = desktop
    state["desktop_via"] = "L1w_comtypes_lookup_workaround"
    return {"backend": "uia", "patched_points": patched}


if "desktop" not in state:
    record("L1w_pywinauto_init_with_comtypes_workaround", l1w)

if "desktop" in state:
    desktop = state["desktop"]

    # --- L2: desktop root census -------------------------------------------
    def l2():
        from pywinauto.controls.uiawrapper import UIAWrapper
        from pywinauto.uia_defines import IUIA

        root = UIAWrapper(IUIA().root_element)
        result = census(root)
        result["desktop_via"] = state.get("desktop_via")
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

# --- L5: Wine's UIA *runtime*, via the binding generated from Wine's own ---
# typelib (comtypes.gen.UIA_wine_private). pywinauto cannot be the client
# on Wine 11 (L1/L1w), so this series measures the runtime directly:
# CUIAutomation creation, root element, tree census, pattern action.
def com_census(automation, root_el, max_nodes=20000):
    count = 0
    named = 0
    max_depth = 0
    capped = False
    stack = [(root_el, 0)]
    while stack:
        el, depth = stack.pop()
        count += 1
        if count > max_nodes:
            capped = True
            break
        if depth > max_depth:
            max_depth = depth
        try:
            name = el.CurrentName
        except Exception:
            name = ""
        if name:
            named += 1
        children = []
        try:
            child = automation.ControlViewWalker.GetFirstChildElement(el)
            while child is not None:
                children.append(child)
                child = automation.ControlViewWalker.GetNextSiblingElement(child)
        except Exception:
            children = []
        for c in children:
            stack.append((c, depth + 1))
    return {
        "elements": count,
        "named": named,
        "max_depth": max_depth,
        "capped": capped,
    }


def l5a():
    import comtypes
    import comtypes.client

    mod = comtypes.client.GetModule(r"C:\Windows\System32\UIAutomationCore.dll")
    out = {"gen_module": str(getattr(mod, "__name__", type(mod)))}
    try:
        automation = mod.CUIAutomation()
        out["instantiation"] = "CUIAutomation() from generated module"
    except Exception as exc:
        out["coclass_error"] = repr(exc)
        from comtypes import GUID

        automation = comtypes.client.CreateObject(
            GUID("{FF48DBA4-60EF-4201-AA87-54103EEF594E}"),
            interface=mod.IUIAutomation,
        )
        out["instantiation"] = "CreateObject(standard CLSID_CUIAutomation)"
    state["automation"] = automation
    state["uia_mod"] = mod
    root = automation.GetRootElement()
    state["com_root"] = root
    out["root_name"] = root.CurrentName
    out["root_control_type"] = root.CurrentControlType
    return out


record("L5a_direct_com_automation_create", l5a)


def l5b():
    if "automation" not in state:
        raise LookupError("L5a did not produce an automation object")
    automation = state["automation"]
    root = state["com_root"]
    result = com_census(automation, root)
    tops = []
    child = automation.ControlViewWalker.GetFirstChildElement(root)
    while child is not None:
        tops.append(
            {
                "name": child.CurrentName,
                "control_type": child.CurrentControlType,
                "class": child.CurrentClassName,
            }
        )
        child = automation.ControlViewWalker.GetNextSiblingElement(child)
    result["top_level"] = tops
    return result


if "automation" in state or True:
    record("L5b_direct_com_root_census", l5b)


def l5c():
    if "automation" not in state:
        raise LookupError("L5a did not produce an automation object")
    automation = state["automation"]
    root = state["com_root"]
    # Locate the Notepad window among the root's children.
    notepad = None
    child = automation.ControlViewWalker.GetFirstChildElement(root)
    while child is not None:
        nm = child.CurrentName or ""
        cls = child.CurrentClassName or ""
        if "Notepad" in nm or cls == "Notepad":
            notepad = child
            break
        child = automation.ControlViewWalker.GetNextSiblingElement(child)
    if notepad is None:
        raise LookupError("no Notepad window among root children")
    state["com_notepad"] = notepad
    result = com_census(automation, notepad)
    result["window_name"] = notepad.CurrentName
    result["window_class"] = notepad.CurrentClassName
    # Find the Edit element (control type 50004) in the subtree.
    edit = None
    stack = [notepad]
    while stack and edit is None:
        el = stack.pop()
        try:
            if el.CurrentControlType == 50004:
                edit = el
                break
        except Exception:
            pass
        try:
            c = automation.ControlViewWalker.GetFirstChildElement(el)
            while c is not None:
                stack.append(c)
                c = automation.ControlViewWalker.GetNextSiblingElement(c)
        except Exception:
            pass
    if edit is None:
        result["action"] = "NOT_RUN: no Edit element in Notepad tree"
        return result
    mod = state["uia_mod"]
    pat = edit.GetCurrentPattern(10002)  # UIA_ValuePatternId
    if pat is None:
        result["action"] = "NOT_RUN: Edit element exposes no ValuePattern"
        return result
    try:
        val = pat.QueryInterface(mod.IUIAutomationValuePattern)
    except Exception:
        val = pat
    marker = "uia-marker-wine11"
    before = val.CurrentValue
    val.SetValue(marker)
    after = val.CurrentValue
    result["action"] = {
        "value_before": before,
        "value_after": after,
        "readback_match": after == marker,
    }
    if after != marker:
        raise AssertionError("set-value readback mismatch: %r" % (after,))
    return result


record("L5c_direct_com_notepad_census_and_action", l5c)

if "desktop" not in state:
    for _name in (
        "L2_desktop_root_census",
        "L3_notepad_census",
        "L4_set_value_readback",
    ):
        report["layers"][_name] = {
            "status": "NOT_RUN",
            "reason": "pywinauto uia backend never initialized (see L1/L1w); "
            "the runtime is measured via the direct-COM L5 series instead",
        }

with open(OUT, "w", encoding="utf-8") as fh:
    json.dump(report, fh, indent=2)
print(json.dumps(report, indent=2))
