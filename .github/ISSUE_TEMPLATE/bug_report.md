---
name: Bug report
about: Something draws wrongly, crashes or fails to link
labels: bug
---

**What happened, and what you expected**


**The program** (name, where to get it, or a minimal source; the shaders if they fail to link)


**System**
- Amiga model, PiStorm version, Raspberry Pi model (4B / CM4):
- Emu68 version:
- AmigaOS version, RTG system (Picasso96 / CyberGraphX), screen mode and depth:
- ogles3.library version (`Version LIBS:ogles3.library FILE FULL`) or commit:

**The library's log**
Run the program after `SetEnv OGLES3/LogFile RAM:ogles3.log` and attach `RAM:ogles3.log`
(after a crash: run `OGLES3Log` before rebooting if the machine still responds).
If a shader failed to link, attach `T:ogles3_missing_shaders.txt` too, if there is one.

**Crash requester or SmartCrash/Enforcer output, if any**
