; drive.ahk — Phase 1 proof drive for the instrumented AutoHotkey build.
; Run BY the built (instrumented) AutoHotkeyU64.exe:
;   AutoHotkeyU64.exe drive.ahk <proofDir>
; Exercises, in order: SendInput (array path), Send (event path),
; SendPlay (playback path), mouse move+click, a whole-call rate-limit
; refusal (600-event burst), and the control channel (pause / resume /
; abort) coordinated with control_driver.py via flag files.
; Readbacks of the target's text are the ground truth verify.py checks
; the trace against.

#NoEnv
#SingleInstance Force
SetWorkingDir %A_ScriptDir%
SetBatchLines -1

proofDir := A_Args[1]
statusFile := proofDir . "\drive-status.txt"
FileAppend, start`n, %statusFile%

; --- Target: a fresh classic Notepad window -------------------------
Run, notepad.exe
WinWait, ahk_class Notepad, , 15
if ErrorLevel
{
    FileAppend, FAIL notepad did not open`n, %statusFile%
    ExitApp, 2
}
WinActivate, ahk_class Notepad
WinWaitActive, ahk_class Notepad, , 5
WinMove, ahk_class Notepad, , 100, 100, 800, 600
Sleep, 400

; --- Phase A: SendInput (array path) --------------------------------
SendInput, iu-ok-7391

; --- Phase B: Send (event path, keybd_event) ------------------------
Send, EV

; --- Phase C: SendPlay (journal playback path) ----------------------
SendPlay, PL
Sleep, 400

; --- Phase D: mouse move + click inside the edit area ---------------
CoordMode, Mouse, Window
MouseMove, 120, 90, 0
Click, 120, 90
Sleep, 250

; Readback 1: text after phases A-D.
ControlGetText, text1, Edit1, ahk_class Notepad
FileDelete, %proofDir%\readback1.txt
FileAppend, %text1%, %proofDir%\readback1.txt

; --- Phase E: burst — 300 chars = 600 events in ONE SendInput call --
; Config bucket is 60; the whole call must be refused, text unchanged.
burst := ""
Loop, 300
    burst .= "x"
SendInput, %burst%
Sleep, 250
ControlGetText, text2, Edit1, ahk_class Notepad
FileDelete, %proofDir%\readback2.txt
FileAppend, %text2%, %proofDir%\readback2.txt

; --- Phase F: control channel (pause -> refused send; abort -> refused)
FileAppend, ready, %proofDir%\ctl-ready.flag
Loop, 900
{
    if FileExist(proofDir . "\ctl-go.flag")
        break
    Sleep, 100
}
SendInput, PAUSED-MARKER
Sleep, 250
Loop, 900
{
    if FileExist(proofDir . "\ctl-go2.flag")
        break
    Sleep, 100
}
SendInput, ABORT-MARKER
Sleep, 250
ControlGetText, text3, Edit1, ahk_class Notepad
FileDelete, %proofDir%\readback3.txt
FileAppend, %text3%, %proofDir%\readback3.txt

FileAppend, done, %proofDir%\drive-done.flag
WinClose, ahk_class Notepad
ExitApp, 0
