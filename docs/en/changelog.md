# Changelog

[简体中文](../zh-CN/changelog.md) · **English**

A version is `<macOS version>-<our port's version>`, for example `27.3-0.0.1`.

- The first part is the macOS that the version is built for and tested with. It changes only when we move to another macOS.
- The second part is ours. Every version that goes to the Surface gets a new number, also if it turns out not to work.
- The newest version is on top. Each entry says what changed, what was measured on the Surface, and what is not known. Something checked on a Mac alone is marked as such.

## 27.3-0.0.15 (2026-12-29)

It reaches the desktop and runs fairly smoothly. The battery and Wi-Fi icons still have the wrong shape; the cause is found.

It takes back what made 27.3-0.0.14 slow, and shortens the stops when windows open and things move.

- **Drawn straight into memory again.** Memoryless textures use real memory once more, and the driver draws into it directly, not in tiles. This part is as in 27.3-0.0.13.
- **Memory of textures is used again.** The driver keeps memory that was given back for the next texture, but never did so for large ones: the translation library marked all large blocks as memory whose address can be asked for again, and the driver does not keep such memory. The mark is a debugging aid and is no longer offered. The memory of memoryless textures now also stays for 30 seconds instead of 1, up to 384 MiB, and a large block may serve a smaller texture. When the system runs short of memory all of it goes back. See patch 0012.
- **Small images.** The answer for the alignment of rows is now 64 bytes, as UniXNU answers on iOS, so that small images such as the icons in the menu bar are used where they are. 27.3-0.0.14 said 256, and most small images had to be uploaded first.
- **Shifted images.** When an image begins at an address that is no multiple of 64, the hardware drops the low bits of the address and the picture is shifted by up to 48 bytes. Such an image is now copied first. All earlier versions had this fault.

The changes of 27.3-0.0.14 for videos and window heights stay.

**Checked on a Mac**

- [measured] Of 483 pictures (windows, videos, images in memory, icons) only the 66 that begin at an unaligned address are copied, as intended. 27.3-0.0.13 copies 220 others, and would shift those 66.
- [measured] 8 passes over the whole screen with a memoryless texture beside it are all drawn directly. 27.3-0.0.14 cuts each into 5 tiles.
- [measured] Three windows opened one after another, each with 48 textures of growing size: for the second and third the kernel is asked for large blocks 1–4 times, with 27.3-0.0.13 16 times. The most memory held at once grows from 422 to about 600 MiB.

**Measured on the Surface** (2026-12-29, one start, about 150 seconds)

- [measured] All 1906 submissions ended, with no GPU error. Slow calls that ask for a texture's memory fell from 500 (0.0.13) to 24.
- [measured] The GPU never went beyond 572 MHz, where 0.0.13 and 0.0.14 ran at 1185 MHz. The new version did not recognise the clock note that 0.0.14 left after a normal shutdown, and began again from the safe clock.
- [measured, reproduced on a Mac] The wallpaper and some small images were copied in every frame again, about 5 GiB in all. The system hands them over as read-only memory without a callback for its release, and the front end made a copy of them first.
- [photo, cause found on a Mac] The arcs of the icons were filled in. To draw them, overlapping triangles of one draw each read the old value, add to it and write it back. Metal keeps that order. Since a7xx Mesa no longer sets the hardware's switch for it in this kind of drawing (MR 28597), and the inner edges, drawn later, were lost.

**Not known**

- Whether videos have the right colours on the real GPU.

## 27.3-0.0.14 (2026-12-29)

It reaches the desktop, but is slower than 0.0.13, and the battery and Wi-Fi icons are slightly wrong. Use 0.0.13 for now.

It removes the four needless costs found in the log of 27.3-0.0.13, which copied 24–38 MiB in each frame and caused part of the stops.

- **Video pictures.** The front end copied each video picture, whose brightness and colour lie in two planes, before it used it: about 24 MiB a frame at 4K. It now uses the picture's own memory.
- **Windows whose height is no multiple of 4.** The driver rounds the height up to one, and a window's memory does not have those rows, so the whole window was copied. A picture that is only read does not need them. Patch 0011 leaves that step out; it is the part of UniXNU's turnip-opt-c-explicit-linear-exact-height.patch (60f7305) that is on by default there.
- **Images in memory.** The system asks the device how many bytes a row must be aligned to. We always said 16 where the driver needs 256, so none of the images the system prepared could be used. The answer is now 256.
- **Memoryless textures.** Core Animation keeps pictures in them that are needed within one pass only. They now take no memory when they are made, and get none from a pass that does not keep them. Patch 0012 gives the driver a function through which the translation library says so at the end of a pass. That function is our own; upstream has none.

**Checked on a Mac**

- [measured] 351 pictures (the window sizes seen in the log, 8 and 10 bit video, images in memory): none is copied any more. 27.3-0.0.13 copies 220 of them, 0.0.11 copies 303.
- [measured] 16 memoryless textures of 2048 × 1280 take less than 1 MiB together after they are made and drawn into; with 27.3-0.0.13 they take 257 MiB as soon as they are made.

**Measured on the Surface** (2026-12-29, one start, about 100 seconds)

- [measured] All 951 submissions ended, with no GPU error. 847 submissions copied 86 MiB in all (0.0.13: 24–38 MiB in each frame).
- [measured] A submission of the window system takes the GPU 4.0–6.6 ms (0.0.13 at the same time after the start: 2.4–4.2 ms).
- [measured, reproduced on a Mac] The memoryless textures are the cause. To give them no memory the driver draws in tiles, which reads the whole screen in and writes it back for a single small rectangle. Those that a pass reads back get memory from the kernel anew each time.

**Not known**

- Why the icons are wrong. Three things changed for them: small images are uploaded, the menu bar's blending is drawn in tiles, and the menu bar's picture is read in place.
- Whether videos have the right colours on the real GPU.

## 27.3-0.0.13 (2026-12-29)

It reaches the desktop and is smoother than 0.0.11; short stops are left.

It corrects the fault that stopped 27.3-0.0.12 at the progress bar, and keeps an application's GPU error to that application's own picture.

- **A shader compiled wrong.** When Mesa's ir3 compiler assigns shared registers, it could move a value in one branch while the other branch read it at the new place. The vertex shader of RenderBox, which SwiftUI draws with, lost the upper 32 bits of a buffer's address that way. Mesa has a guard: it compares the register a value gets with the one its merge set prefers. An optimization of October 2025 (c544f42a7956) resets the preferred register first, so the comparison never held. Patch 0010 leaves that reset out of this allocator. Upstream had not fixed it by 2026-12-28.
- **The GPU goes on after an address with nothing behind it.** The register that controls the GPU's address translation gets its HUPCF bit, as in Linux's arm-smmu-qcom and in Guoguang's driver (X1EAdrenoCp.cpp, 0x1167): the access that went wrong is void, and those behind it are done as usual. Without it one error made every later access fail, and our kernel stopped the whole GPU service. Now the kernel notes whose it was and which address, clears the error and goes on. Commands that never end (a hang) still stop the service.
- **Two more checks before a version goes to the Surface.** This Mac's own RenderBox draws 25 pictures with 400 shapes; and the shaders of all tests are compiled by a driver with Mesa's own checks on. The driver that system processes use is built without them, and the tests happened to load that one, so nothing was noticed.

**Checked on a Mac**

- [measured] The 6 drawing programs that 0.0.12 used while it started, read back from the Surface: the driver before compiles 4 of them wrong, at 18 places each; this one none.
- [measured] The 25 pictures of RenderBox: the driver of 27.3-0.0.12 ends with an error at the first, this one draws all.
- [measured] On the simulated GPU, after an application or the window system reads an address with nothing behind it, all three go on drawing, and the log says whose it was and which address; commands that hang still stop it.

**Measured on the Surface** (2026-12-29, one start, about 4 minutes)

- [measured] It reached the desktop. All 8250 submissions ended, with no GPU error and no address with nothing behind it.
- [measured] While busy, the median is 89 frames a second (0.0.11: 60), and a submission of the window system takes the GPU 2.4–3.8 ms (0.0.11: 4.3–9.6 ms).
- [measured] After the first 60 seconds there were 348 gaps of 20 ms and more, 14.3 seconds in all. 139 of them were in making a texture: Core Animation's memoryless textures take real memory in the new library, at about 12 ms each time.
- [measured] Each frame still copies 24–38 MiB. All causes are reproduced on a Mac: 4K video pictures (about two thirds), windows whose height is no multiple of 4, and images in memory whose rows are not aligned enough.

**Not known**

- Whether the real GPU goes on after such an address with HUPCF set, as it does under Linux: there was none this time.
- Whether the compiler gets other shaders wrong. The checks cover the pictures we draw and RenderBox.

## 27.3-0.0.12 (2026-12-29)

**It did not reach the desktop. Do not use this version.** It stopped at the Apple logo with a full progress bar, and only the pointer moved.

This version replaces the library that translates Metal to Vulkan. The aim is to end the copies of pictures that were left in each frame of the window system, and to spend less CPU time.

- **The library as its author has rewritten it** ([steelbrain/metal2vulkan](https://github.com/steelbrain/metal2vulkan) 2026-12-28), in place of the older one in xnulinux's plug-in. For blur and glass the window system draws into a picture and reads it in the same pass. To do that in place the older library needs a feature that Turnip lacks, and copies the whole picture each time without it; the new one reads in place with what Turnip has.
- **The bridge is written again.** The new library has an interface of its own, so all 166 functions that the front end calls are implemented anew; the front end is unchanged. This part is GPL-2.0 and lies apart in `drivers/gpu/translator/`, with our 5 patches to the library; the library's sources are fetched when it is built and are not in the repository. The plug-in now carries this library itself. The fallback plug-in that draws on the CPU keeps the older one.
- **A picture is used at its own row length.** The library did so only where that length is the driver's own choice; our patch makes it take the picture's.
- **A correction in Turnip** (from UniXNU): when several passes in a row read what they draw into, the later ones stay out of tile memory too. They could have read old pixels.
- **Which copies there are is recorded.** The window system's log names the 8 largest kinds each 10 seconds: direction, format, size and how often. 0.0.11 had only the sums, which do not say where they come from.

**Checked on a Mac**

- [measured] 3178 combinations of more than 10 formats, 7 usages, 5 views and 7 ways of drawing, by the driver's own count: with 0.0.11, 2165 of them copy in every frame, 448 of those by reading what they draw into; with this version none does, from the first frame on. The kernel here is a stand-in that does not draw.
- [measured] For the same 58 scenes the GPU gets 35763 command packets instead of 113717.
- [measured] Encoding one draw takes 0.31 us of CPU time instead of 1.2; for a frame of 30 draws the whole process takes about 385 us instead of 473–527.
- [measured] On the CPU renderer 186 of 205 scenes are equal to the older library's byte for byte; the other 19 are extended-range formats and differ by at most 2 steps of 1023.
- The GPU command checks, the unit tests, the replay of the logs, and the rehearsal of updating the boot disk and going back to 27.3-0.0.11.

**Measured on the Surface** (2026-12-29, one start)

- [measured] 53.2 seconds after the start ControlCenter's first drawing read the address `0xbe010080`, with nothing behind it, and the GPU service stopped. The window system had drawn 147 times by then, and all of it had ended well.
- [measured, reproduced on a Mac] The cause is Mesa compiling one of RenderBox's shaders wrong, see 27.3-0.0.13. The older library does not compute addresses in two halves, so this had not come up before (inferred).

**Not known**

- Whether the real GPU draws it right. This Mac does not have that GPU: for pictures that are read while they are drawn the commands were checked, not the pixels.
- By how much the GPU time of a frame goes down. The log of 0.0.11 shows that there is another source of copies besides these; whether the new library ends it too will be in this version's log.
- All drawing programs are compiled once more, so the first start has stops of some seconds, as after the updates before.

**Different from the older library**

- After a GPU error that loses the device, the new library does not try to make the device again: a program that uses the GPU has to be started again, the window system too.
- Cubic sampling is done as linear (as UniXNU does), so scaled icons may look a little softer.
- A few video formats (P3 matrix, compressed) and two-dimensional array textures laid over buffers are no longer supported; the front end then copies, as it did before, or refuses.

## 27.3-0.0.11 (2026-12-29)

It ran on the Surface once, for about 5 minutes, without an exit or a restart. The translation layer accepted shared pictures in place and less graphics memory is used, but the window system still copies a lot and reading web pages is not smooth yet.

This version makes the change of 0.0.10 that did not take effect, "a shared picture has no second copy", take effect, and adds records that tell where the time of a frame goes.

- **The driver has a name of its own.** The translation layer keeps what it found out about a driver on disk, and knows the driver by its name. The driver of 0.0.10 could use a shared picture in place, but its name was the old one, so the old answer was applied and each picture was still copied whole before each use. The name now comes from the driver's sources together with our patches: when they change, it changes, and the translation layer checks again.
- **The limit of memory lent to the GPU goes from 1536 MiB to 3072 MiB.** With pictures used in place, the copy that the window system kept (up to 1161 MiB in 0.0.10) is gone, and the picture's own memory is lent to the GPU instead. Upstream's driver has no separate limit of this kind. The memory in use does not grow by this.
- **The driver counts its copies.** It records how often and how many bytes it copied between buffers and images, and the window system's log gets a line every 10 seconds.
- **What the threads are doing is recorded again.** When the window system submits no new drawing for more than 20 ms, where each thread stands is written down. 0.0.7 used this; it was off from 0.0.8. While a web page was read with 0.0.10 there were 116 such gaps, and half of them have no cause found.
- One more check on the host: the new version runs with the cache that the driver of 0.0.9 wrote. That is the case that went wrong in 0.0.10; the checks always began with an empty cache and did not see it.

**Checked on a Mac**

- [measured] 4 pictures of the size of a web page, used in every frame. In the first run after the driver changed, the translation layer checks the driver first and still copies each picture each frame meanwhile; at the 233rd command buffer (less than a second) the copying ends, and from then on and in the next run it is 0 KiB. The same with the cache that the driver of 0.0.9 wrote (at the 229th), where 0.0.10 with that cache copies on.
- The picture checks, the GPU command checks, the unit tests, the replay of the logs, and the rehearsal of updating the boot disk and going back to 27.3-0.0.10.

**Measured on the Surface**

- [measured] The translation layer checked the driver again; the answer is "can be used in place" for the window system and for the applications. Under the old driver's name it was "cannot" for all.
- [measured] The window system's own graphics memory peaked at 1702 MiB (2519 in 0.0.10). Out of memory was recorded 41 times (446 in 0.0.10), and the window system did not end. The two runs differ in length and pages, so this is a rough comparison.
- [measured] In use there are still about 15–27 copies from buffers to images in each frame, 3–38 MiB a frame on average, and about 10–17 small copies between images.
- [measured] GPU time of a frame 5.1–9.6 ms (9.4–12.9 while browsing in 0.0.10), 50–69 frames a second on a 120 Hz panel.
- [measured] Between 60 and 130 s there were 162 gaps of more than 20 ms, 8.4 s together; in only 8 of them did every thread wait with nothing to draw. In the others threads were busy, most often encoding drawing commands. This was the first start after the update, which includes making the drawing programs again.

**Not known**

- What the remaining copies are made of. [measured on a Mac] With the Surface's own answers, among some hundreds of uses only one with correctly declared usage still copies in every frame: drawing into a picture and reading it in the same pass, which copies it whole each time. [inferred] The window system's blur and glass effects do this. One record shows that there is another source as well.
- The colours (red and blue exchanged or not): no feedback yet.
- Whether longer use and larger pages still use up the GPU addresses.
- The graphics driver changed, so the drawing programs that were compiled already are made once more: the first use has stops of some seconds (5.7 s and 2.5 s in 0.0.10).
- Each program has a cache of its own, so the window system and every application check the driver once at their first start after the update. Only from the second start on is nothing copied from the beginning.

## 27.3-0.0.10 (2026-12-29)

It has run on the Surface once. After about 3 minutes of large web pages the window system ran out of GPU addresses and ended, and the login screen came back.

This version makes the window system take less GPU memory: with 0.0.9 it used up its 3 GiB of GPU addresses while large pages were shown, and 404 textures could not be made.

- **Shared pictures are no longer kept twice.** The GPU should read the pictures of web pages and windows where they are. The driver did not let an image be made there, so each picture had a full copy on the GPU's side, copied in before use and copied back after drawing. When the first texture failed with 0.0.9, these copies took an estimated 0.9 GiB. Upstream UniXNU had the same problem, and its patch is used as it is. The translating library first checks on the GPU whether this way is right, and goes back to copying if it is not.
- Two upstream corrections of colour come with it. Without them red and blue could change places when something is drawn straight into a shared picture, and the library's check would not notice, because it uses grey pictures only.
- **Pictures of the moment take no real memory any more.** For each frame macOS uses several pictures that exist only while it draws (memoryless textures). For simple drawing the driver used to draw straight into memory, and such a picture then held a piece of real memory from there on. Such drawing now happens in the GPU's own fast memory, and the picture takes none. The method is upstream UniXNU's; we only fitted it to our version.
- Two small upstream fixes come with it: what the GPU is done with is taken back before the kernel is asked for more, and a conflict between two threads that free and make buffers at the same time is gone.
- **Less repeated work when a picture is handed to the GPU.** With 0.0.9, 222 of these took more than 5 ms, 16 ms on average. We asked for the address of each page of memory, and each time the system counted from that page to the end of the contiguous memory, so large pictures took ever longer. Now we ask run by run, as upstream does.
- The journal notes the three steps of handing over (pinning the memory, waiting for the GPU's turn, mapping) separately when one takes 5 ms or more, with the number of pages.
- WindowServer's GPU addresses go from 3 to 4 GiB, upstream's default, as a reserve only. The applications' addresses begin at 5 GiB because of that.
- The new range has a 4 GiB line in it. Known GPU firmware can read the wrong thing where commands cross that line, so the driver lets no buffer cross it.

**Checked on a Mac**

- [measured] In the same test (8 ordinary temporary textures and 11 memoryless ones for each frame, 3 frames at once) the window system's peak went from 1091 to 516 MiB. With memoryless textures alone it went from 706 to 131 MiB, which is next to nothing for them.
- [measured] The time of asking page by page, measured alone: with fully contiguous memory about 7 ms for a picture of 22 MiB and about 26 ms for 44 MiB; run by run less than 0.01 ms. How contiguous the pictures on the Surface are is not known, so this is one cause and not necessarily the only one.
- [measured] The 4 GiB of addresses were filled, half of them freed and filled again; no buffer crossed the 4 GiB line.
- The picture checks, the checks of GPU commands, the unit tests, the replay of logs, and rehearsals of updating the boot disk and going back to 27.3-0.0.9.

**Measured on the Surface** (one start of about 3 minutes)

- The GPU addresses were still used up: 446 textures could not be made. The last was a temporary picture of the whole screen, and WindowServer ended there. The machine itself did not restart, and the GPU made no error.
- **The change for shared pictures had no effect.** The translating library keeps its finding that this driver cannot use shared pictures in place on disk, and knows the driver by Mesa's version. We changed the driver but not that version, so it went by the old finding. This was reproduced on a Mac; once it checks again, 40 shared pictures take 193 MiB of the window system's own memory instead of 513.
- Handing pictures to the GPU was slow mainly because it copies them once the addresses are used up; the time is not spent in the kernel.
- With an idle desktop the window system takes about 0.7 GiB; with 0.0.9 it was about 1.0.
- Two longer stops at first use (5.7 s and 2.5 s), because drawing programs were made again.
- Not smooth before the addresses ran out either: while browsing, the window system needs 9 to 13 ms of GPU work for each frame (about 5 ms while a window is dragged), the GPU is busy 76 to 85 % of the time, and the picture changes only 54 to 63 times a second. Besides, it stopped for 20 ms or more between two frames 116 times, 5.9 s in all; half of that has no cause found yet.

**Not known**

- How much it saves on the Surface, and whether large pages still use everything up. About 1 GiB of what 0.0.9 used is still unexplained.
- Whether shared pictures can be used in place. This Mac does not have that GPU, so the library's check gives an answer only on the Surface, and colours have to be looked at there too.
- Ordinary temporary textures (not memoryless) take as much as before, several times what is in use at once.
- The GPU driver has changed, so drawing programs that were compiled before are made again once. The first use may show a few more short pauses.

## 27.3-0.0.9 (2026-12-29)

It has run on the Surface once. Safari's pages are drawn by the GPU now; with large pages the window system runs out of GPU addresses.

This version does one thing: Safari's pages are drawn by the GPU.

- The WebKit process that draws pages has a sandbox of its own, which does not let it ask for the size of a memory page. Our Adreno driver and the library that translates Metal both ask for it. Without an answer the device does not open, or pictures are copied one by one.
- Our kernel now lets every program read this one number without asking the sandbox first. That covers two names, `hw.pagesize` and `hw.pagesize_compat`, and only reading them. The size of a page is a fixed number that every program can see in the system's common memory page anyway, so nothing private is given away. All other limits of the sandbox stay as they are.
- The GPU driver is unchanged, so drawing programs that were compiled before are still used.
- Upstream xnulinux had [the same problem](https://github.com/AFK-surf/xnulinux/issues/20) and changed the source of its driver. We have the translating library only as a compiled file, which a change of source would miss, so it is done in the kernel.

**Checked on a Mac**

- [measured] Within the limits that this Mac's macOS sets WebKit for sysctl and system calls, the device does not open, as on the Surface. With only these two names allowed, the unchanged plug-in opens the Adreno, makes a pipeline, and draws 60 frames straight into shared pictures without copying.
- The core kernel was compiled again and compared byte by byte with the last one: the differences come from this patch alone.
- The other unit tests, the replay of logs, and rehearsals of updating the boot disk and going back to 27.3-0.0.8.

**Measured on the Surface** (one start of about 3 minutes, on external power)

- WebKit's drawing process uses the GPU: 1683 submissions of 1.5 ms on average. It ran from beginning to end; in the last version it was so slow that it was started again once.
- Four page loads each showed content within 0.8 s.
- The stop of the whole picture for 2.3 s did not come back. WindowServer waited for the GPU for 122 ms at most.
- **New problem**: while large pages are shown, WindowServer uses up the 3 GiB of GPU addresses that we give it. 404 textures could not be made, and what they show may be missing. The last version came close, with 2.9 GiB at most. Upstream had the same and raised its limit to as much as 7 GiB.

**Not known yet**

- Why WindowServer needs so much: the textures that can be accounted for when it fails add up to about 1.2 GiB.

## 27.3-0.0.8 (2026-12-29)

It has run on the Surface once. Safari opens web pages now, but it stutters; the touch screen works.

**Safari quits after it is opened**

- The cause is the system's OpenGL renderer. It asks which Apple family the GPU belongs to, our Metal plug-in said none, and the renderer then ends the whole program with "Unknown GPU!!". Safari looks for OpenGL as it starts, so it quit after about two seconds. The [UniXNU port to the Xiaomi Pad 8 Pro](https://github.com/lenzhang/UniXNU-xiaomipad8pro) was the first to find this. [measured] On a Mac we got the same end with the system's own renderer. The Surface's log says only that Safari ended both times after about two seconds with the same signal, so that the two are one is still inferred.
- This renderer alone is now told yes; every other program gets the same answer as before. The command queue that it needs for a context is there as well.
- Apps that really draw with OpenGL still do not show correctly. That needs another translation of shaders, which upstream does not have either.

**Touch screen**

- The touch screen used to act as a mouse with one button. It is now a touch screen to macOS, bound to the built-in display, with up to ten fingers, and the system gets each touch, move and lift itself.
- This is how Guoguang's upstream project does it (`x1e-touch-native=2` in its default boot entry), and its `touch-native.h` is reused as it is. The Surface's panel reports in another format, so reading it is our own: the number and place of each finger, and several reports put together when there are more fingers than one report holds.
- [upstream docs] On the Xiaomi tablet a tap is a click, a long press a right click, moving one finger drags with the left button, and two fingers zoom and rotate. Areas that scroll do so with a finger.
- Two gestures stay as they were: swiping from the right edge sets the brightness, and holding the top left corner for 3 to 8 seconds turns the picture.

**Other**

- The sampling of functions in 27.3-0.0.7 is off, since its question is answered. Operations of 5 ms or more still leave their name and time, to compare versions.
- [measured] The records of 27.3-0.0.7 were looked at again. Compiled drawing programs have been kept all along, and ordinary apps go on using them after a restart and in a new version. Of 155 slow operations 117 took between 5 and 10 ms, and what the samples show most often is reading these results back from the external disk (10 of 21), with 7 in translating or compiling. So most slow operations are probably waiting for the disk (inferred). Upstream does nothing about this, and neither does this version.

**Checked on a Mac**

- The system's OpenGL renderer accepts the new plug-in and makes a context; with the unchanged plug-in the same test still ends with "Unknown GPU!!".
- Touch screen: one and several fingers, fingers that change their order, seven fingers in two reports, lost and broken reports, and which fingers belong to the brightness and rotation gestures.
- In the simulated environment the new plug-in draws the same pictures as the CPU renderer. Its log has no samples any more, and slow operations still have their times.
- The other unit tests, the replay of logs, and rehearsals of updating the boot disk and going back to 27.3-0.0.7.

**Measured on the Surface** (one start of about 3 minutes, on external power)

- Safari opens and loads web pages, and no longer quits by itself.
- **Safari stutters because the CPU draws the pages.** WebKit draws them in a GPU process of its own, whose sandbox does not let it ask for the size of a memory page. Our Adreno driver could not open for that reason, and the process went back to drawing on the CPU. It was once so slow that Safari took it for hung and started it again. The same limits show the fault on a Mac, where the fix has been tried as well; it is for the next version.
- Touch screen: macOS takes it as the touch screen of the built-in display. A report of the panel holds five fingers; each of 88 touches had its lift, and no report was refused.

**Not known yet**

- The whole picture stopped once for 2.3 s, while Safari was loading pages. The drawing on the CPU may be the cause of this too; the next version will tell.
- Whether touches are in the right place after the picture is turned. This was not tried.

## 27.3-0.0.7 (2026-12-29)

It has run on the Surface once. This version was for finding the cause of the pause of about 50 ms while a window is dragged. **It turned out to be no pause at all.**

- [measured] In the drag tests from rc24 to 27.3-0.0.6 the longest pause almost always comes about 6.55 s after the start, when the window first reaches the top left corner of the screen. WindowServer hands over no new frame for about 47 ms then, and neither the GPU nor the display is waited for.
- WindowServer's log names each drawing operation of 5 ms or more. When no new frame has come for 12 ms, it also notes every 3 ms which function is running. Only names of functions are written, nothing of the picture.
- The device log has the time of each change of the CPU's level, to see whether these changes make frames late.
- A new tool, [`pause_report.py`](../../diagnostics/pause_report.py), lays these records beside each other.

**Checked on a Mac**

- The recording: slow operations have a name and a time, a busy thread shows the function it is in, an idle one gives no false report, and the number of lines is limited.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.6.

**Measured on the Surface** (one start, two drag tests in a row, on external power)

- **In these 50 ms the test window is meant to stand still.** It moves along a curve, and its position is rounded to whole points. In the top left corner it turns in both directions at once, and the computed position stays the same for about 50 ms, so there is no new frame to draw. Both tests, the record of the running functions and the formula of the curve agree.
- The analysis no longer counts this as a pause, and all versions are computed again. The slowest 1 % was too low before:

| 120 Hz, 15 s of automatic dragging | 27.3-0.0.2 | 27.3-0.0.5 | 27.3-0.0.6 | 27.3-0.0.7, twice |
| --- | ---: | ---: | ---: | ---: |
| Average | 87.2 FPS | 109.4 | 116.4 | 109.8 / 119.5 |
| 95 % of frames within | 25.1 ms | 16.7 | 8.8 | 16.7 / 8.7 |
| Slowest 1 % of frames | 22.4 FPS | 44.1 | 51.5 | 47.3 / 93.2 |

- The second test meets tier B for 120 Hz. The two differ a good deal; more was going on in the background during the first.
- The changes of the CPU's level do not make frames late: while dragging, the clock never went below the level that the firmware had set.
- **What is really slow** is preparing a drawing program the first time an effect is shown, up to 101 ms for one. This happens mostly right after the desktop appears and when an app is opened for the first time. Most of the 155 cases were probably not compiling but reading earlier results from the external disk (inferred later), see 27.3-0.0.8.

## 27.3-0.0.6 (2026-12-28)

It has run on the Surface once. **For the first time the CPU's clock follows the load**, and dragging a window is smoother again.

**CPU: the second group of cores follows too**

- With 27.3-0.0.5 cores 0 to 5 changed their clock exactly as told, while cores 6 to 11 answered "done" and did not move. Another controller is in charge of them, by a fast channel that the chip's firmware names. Linux prefers that way as well. The second group now uses it.
- Each group has its own self-test. If the second one still does not follow, the clock of the first follows the load alone, and they are no longer both switched off.
- If the machine resets at the second group's step, the next start governs the first group only.

**Checked on a Mac**

- The simulated machine answers as the Surface did with 27.3-0.0.5: the second group ignores ordinary commands and follows the fast channel only. A channel without effect, one at another address and a reset in the middle are tested too.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.5.

**Measured on the Surface** (one start, about two and a half minutes, on external power)

- **The clocks of both groups follow the load**: set to 2208, 4032 and 3436 MHz, the second group ran at 2206, 4028 and 3432. The level changed 788 times without a failure, up to the highest with work and down to 0.9 GHz without.
- The CPU reached 58.5 °C at most. The GPU was at work at 1350 MHz for 90 s and reached 48.0 °C. Neither was slowed down for heat.
- **Dragging a window**: 115.7 FPS on average (108.8 with 27.3-0.0.5). 95 % of the frames came within 8.8 ms (16.7 before), 99 % within 16.9 ms, and the slowest 1 % ran at 44.8 FPS (38.8 before). All four of our goals for 60 Hz are met for the first time. (The slowest 1 % here is by the old calculation, see 27.3-0.0.7.)
- The display was lit after 36.8 s. 27.3-0.0.5, where the CPU's clock did not follow the load, was slower than 27.3-0.0.4 too, so this is not the reason. The cause is not known.

**Not known yet**

- How much power it saves when nothing is done for a while, and how it behaves on the battery.

## 27.3-0.0.5 (2026-12-28)

It has run on the Surface once. The GPU is stable at 1350 MHz and dragging a window is clearly smoother. The CPU's clock does not follow the load yet.

**No less speed on the battery**

- The battery limits of 27.3-0.0.4 are all off, also those for a low charge and for much power out of the battery. The CPU and the GPU may go as high as on external power, and the battery may last less long. The limits by temperature stay.

**The CPU's clock really follows the load**

- 27.3-0.0.4 did not read the whole table of levels, so its self-test did not let it start. The power processor gives one level with each answer, and the driver asked eight times at most. Now it asks until none is left, about 18 for each group, once during the start.
- While frames are moving, the cores never run below the clock that the firmware gave them. So it cannot be slower than before.
- The self-test is more patient: it waits up to 75 ms for a level before it judges the clock. If it does not pass, the raw data needed to find out why are all in the log.

**GPU**

- 1070 MHz has passed, so this version no longer goes step by step: up to 1350 MHz from the start. If the machine freezes there, the next start stays at 1185 MHz. The limits by temperature stay.

**Checked on a Mac**

- The simulated machine now answers as the Surface does: one level at a time, with its real levels and limits. A clock that changes slowly is new.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.4.

**Measured on the Surface** (one start, about 4 minutes, on external power)

- **The GPU passed at 1350 MHz**: 103 s of work without a hang, 45.3 °C at most.
- **Dragging a window**: 108.8 FPS on average, 86.6 with 27.3-0.0.2. 95 % of the frames came within 16.7 ms (25.1 before), 99 % within 17.2 ms (34.1 before), and the slowest 1 % ran at 38.8 FPS (21.1 before).
- **The CPU's clock did not follow the load**: set to 2073, 3417 and 3072 MHz, the first group ran at 2072, 3413 and 3072. The second accepted the commands and did not change, so the self-test switched it all off.
- The display was lit after 38 s, 4.5 s later than with the version before. The cause is not known.

**Not known yet**

- How it behaves on the battery.

## 27.3-0.0.4 (2026-12-28)

It has run on the Surface once. The start is normal again and the GPU went up to 1070 MHz. The CPU's clock did not follow the load yet.

**The slow start of 27.3-0.0.3 is repaired**

- The number of the command that asks for the CPU's levels is right now. If a limit is still found lowered, it is set back to the highest first.

**The CPU's clock follows the load**

- Each of the two groups of cores by itself. It goes up at once when there is work and down only after a while. While frames are moving it stays at 3 GHz or more on external power.
- The chip's firmware chooses the voltage for each level. We do not set it.
- Above 92 °C it goes down step by step, faster above 100 °C, and comes back only below 85 °C. Without a temperature it stays at 3 GHz or less.
- On the battery at most 3 GHz, and 2 GHz below 20 %. When more than 30 W flow out of the battery, it goes down further.
- It tests itself before it is used: the table has to make sense, and on each group three levels are set, read back and measured. If one does not fit, the level of the start is put back and the clock is left alone.
- Before the first use of each step its name is on the disk. If the machine resets there, the next start does not touch the CPU's clock. The boot argument `surface-cpu=0` turns all of this off.

**The GPU goes up to 1350 MHz**

- Three more steps, 1070, 1185 and 1350 MHz, with their settings from Linux too.
- It goes on from the 820 MHz that passed with 27.3-0.0.3. Each step still has to be at work for a minute before the next one opens.
- By temperature: 1350 MHz only up to 66 °C, 1185 MHz up to 69 °C, 1070 MHz up to 72 °C.
- On the battery at most 915 MHz, and 760 MHz below 20 %.

**Not included**

- The memory's clock. Linux has not published what this chip needs for it.

**Checked on a Mac**

- The whole CPU driver on a simulated machine: a normal start, an empty table, a clock that does not follow, a processor that stops answering, a lowered limit, a core that does not answer, a wrong account of the load. It went back or stopped as intended. The numbers of the commands are written into the test one by one, from Linux.
- 161 steady loads all get enough clock, and none makes it jump up and down.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.3.

**Measured on the Surface** (one start, about 5 minutes)

- **The start is normal again**: the display was lit after 33.5 s, with 27.3-0.0.3 after 157 s. Frames, Wi-Fi and 120 Hz are fine too.
- **The CPU's clock did not follow the load**: only the first 8 levels were read, the self-test found the table incomplete, and no level was changed.
- The clock that the firmware gives the CPU: 3.07 GHz for cores 0 to 5, 3.43 GHz for cores 6 to 11.
- **GPU**: 915 and 1070 MHz each passed their minute. 1185 MHz was at work for 33 s without a hang and has not passed yet. 44.2 °C at most.

**Not known yet**

- What a clock that follows the load does for smoothness, heat and battery life.
- How it behaves on the battery. All tests on the Surface so far were on external power.

## 27.3-0.0.3 (2026-12-28)

It has run on the Surface once. **It starts very slowly and must not be used**: a command with a wrong number holds half of the cores at the lowest clock.

**The GPU's clock goes from 572 MHz up to 915 MHz, one step after the other**

- Each step comes with the setting of the adaptive clock that Qualcomm has published (ACD, mainline Linux `b6ff8cec8aaa`). It slows the clock for a moment when the voltage dips. These settings were not sent before. rc22 hung once at 915 MHz, but it also had another mistake that was repaired later, so it is not certain which of the two was the cause.
- They are sent in the order of Linux: first a notice to the chip's always-on processor, then the settings to the GPU's firmware. If the firmware refuses them, the GPU still works, at up to 572 MHz as in 27.3-0.0.2.
- 760, 820 and 915 MHz are not opened all at once. The next step opens when the one below has been at work for a minute and has finished 300 submissions. The progress is written to the disk first.
- After a hang, this version no longer uses that step or any above it. A normal shutdown does not touch the progress. Holding the power button counts as a hang.
- The limits by temperature stay: no 915 MHz above 75 °C, no 820 MHz above 80 °C, no 760 MHz above 85 °C.
- To read the progress first, the GPU starts only after the data volume is mounted. This should take 2 to 3 seconds longer, while the display is still dark.

**CPU: meant to be read only** (it did change a limit, see the measurements below)

- A new driver of its own, `SurfaceCPU`, asks the power processor which levels the two clusters have and which one is set, and measures the real clock of the 12 cores, every 10 seconds for at most 10 minutes.
- It also reads the GPU's speed grade from the fuses once, in preparation for 1350 MHz.
- The name of each of these places is on the disk before it is touched for the first time. If the machine resets there, the next start leaves out all of the CPU's readings.

**Other**

- The changed identifier of the display from 27.3-0.0.2 is gone. It had no effect on the Surface.

**Checked on a Mac**

- GPU firmware that accepts, refuses or does not answer, simulated, and the exchange with a simulated always-on processor.
- The questions about the CPU, against a simulated power processor. This test did not find the mistake, since it had the same wrong number as the driver.
- The way the clock is measured gives 4.51 GHz on an M4 Pro, which runs at 4.5 GHz. Whether it is as exact on this Qualcomm chip is not known.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.2.

**Measured on the Surface** (one start, about 10 minutes)

- **A slow start**: the display was lit after 157 s, with 27.3-0.0.2 after 33 s. Cores 0 to 5 stayed at 354 MHz, cores 6 to 11 ran at 3.43 GHz. The cause is a wrong command where the table of levels was meant: number 5 sets the limits of the clock, and the table is number 4. The wrong number comes from the reference code, and we had not checked it against the protocol. Up to it both versions start at almost the same pace, and after it this one is several times slower.
- **Slow frames too**: the first frame did not reach the panel in time, and from then on the CPU copied each one, in 19.6 ms on average instead of 0.5 ms with 27.3-0.0.2. [inferred] This also comes from the slow CPU.
- **The GPU's steps work**: the firmware accepted the ACD settings. 572, 760 and 820 MHz each passed their minute. 915 MHz was at work for 53 s without a hang, 7 s short of passing. 41.5 °C at most.
- The highest clocks of the two groups of cores are 3.42 GHz and 4.03 GHz.
- The panel is at 120 Hz right from the start, Wi-Fi connected by itself, and a Bluetooth search received 15 replies.

**Not known yet**

- What clock the CPU ran at before the command.
- The full table of the CPU's levels. With the wrong command there was none.
- How much faster dragging a window gets. It was not measured this time.

## 27.3-0.0.2 (2026-12-28)

**Wi-Fi: no connection after the start, or a slow one**

[measured] The system logs of 59 starts were read from the T5. In 33 of them the system's Wi-Fi service came before the interface, and none of these connected by itself. In the other 25, 24 did. Where it connected, every scan took more than 7 s, even one of a single channel.

- The driver told the system only once that the card is available, and too early. Now it repeats that after the interface is switched on.
- The card had another address at every start. The system did not know it again and waited 2 to 6 s longer, and the router saw a new computer each time. The address is fixed now. **So at the first start of this version the router sees a new device once more.**
- [inferred] Each scan also began one of all channels, to find the code of the country. Now a scan of a few channels goes without it, and it is not repeated within 10 minutes.

**Bluetooth: no devices found**

- [measured] Reception works: hundreds of advertisements arrive at every start. The search itself ran a dozen times in earlier builds and always ended in order, with no result. No device was in pairing mode then, so this does not show that it is broken.
- A command that the Bluetooth chip refused at every start is corrected. It tells other devices that this computer supports Bluetooth LE too.
- The log now has the length of each search, the number of results and the strongest signal.

**120 Hz**

- The panel is switched to 120 Hz during the start, and the real rate is measured. If it is wrong, the panel goes back to 60 Hz. The method is Guoguang's for 60 and 90 Hz. The values follow from what was measured on this panel: the pixel clock and the time of a line stay, only the blank lines are halved.
- System Settings offers 120 Hz and 60 Hz for the display.
- If the screen stays black or the machine resets, the next start stays at 60 Hz by itself. The change counts as good once the desktop has been shown for a minute. The boot argument `surface-hz=60` turns all of this off.

**Checked on a Mac**

- The change, the way back and panels that do not match, against a simulated panel. Not one register is written for a panel that does not match.
- The pace of frames and pointer, in a simulated desktop at 120 Hz.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.1.

**Measured on the Surface** (one start, about 3 minutes)

- **Wi-Fi connected by itself**, 36 s after the start, and stayed connected. The soonest before was 52 s. The system's Wi-Fi service again came before the interface, which until now had never led to a connection. The scan before joining takes 0.17 s instead of 7.2 s.
- **The panel runs at 120 Hz**, measured as 119.73 Hz. Changing to 60 Hz and back in System Settings works. At login the system first went back to the 60 Hz it had saved, so 120 Hz has to be chosen once.
- **Dragging a window**: 86.6 FPS on average (59.5 at 60 Hz), but less even. 95 % of the frames came within 25.1 ms (17.1 at 60 Hz), and the slowest 1 % ran at 21.1 FPS (33.4 at 60 Hz). The GPU needs 9.5 ms for a frame, more than the 8.35 ms of 120 Hz.
- The Bluetooth chip no longer refuses the command.

**Not known yet**

- Whether the next start is at 120 Hz at once, and whether Wi-Fi connects by itself every time.
- The Bluetooth search. None was run this time.

## 27.3-0.0.1 (2026-12-28)

The first version under the new name and number. It continues from rc32.

**Changed**

- The boot menu shows `Surface X2 Hackintosh 27.3-0.0.1`.
- Logs, graphics plug-ins and test programs carry the version: `surface-gpu-27.3-0.0.1.log`, `surface-devices-27.3-0.0.1.log`, `SurfaceNative_27_3_0_0_1.bundle`. A further start of the same version gets a number at the end.
- The version is written in one file, [`platform/Version.h`](../../platform/Version.h).

Drivers and graphics are those of rc32.

**Checked on a Mac**

- Starting in QEMU, also from a USB disk, up to the point where the kernel takes over.
- Unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to rc32.

**Measured on the Surface** (one start, about 2 minutes)

- It works as rc32 did, and all logs have their new names. The display was lit after 35.5 s. The GPU finished all 2,522 jobs, at 41.5 °C at most.
- WindowServer began using the GPU 1.3 s after the display was lit, as before rc32. The 3.6 s of rc32 did not come back.
- Dragging a window: 59.5 FPS on average, 33.4 FPS in the slowest 1 % (rc32: 27.9). Nothing in graphics changed, so this shows how much a run varies. The goal of 42.7 is not reached.

**Not known yet**

- Brightness by hand, sliding along the edge of the screen and the rotation gesture left nothing in the log. It cannot tell whether nobody tried or they do not work.

## Before 27.3-0.0.1

The project was called Snapdragon SurfaceDarwin until then. Earlier work was counted in milestones and release candidates. The names stay in the Git history, in the logs and in these records.

| Name | What it reached on the Surface | Record |
| --- | --- | --- |
| M0, M1 | Hardware inventory. A test program started from UEFI and found the processor at EL2 | [Starting and hardware checks](surface-probe.md) |
| M2 | The kernel's first output, with one processor core | [Kernel](surface-m2.md) |
| M3 | The first program ran from a RAM disk | [First programs](surface-m3.md) |
| M4 | All 12 cores, 12 GB of memory | [Processors and memory](surface-m4.md) |
| M5 | The macOS desktop from an external SSD, and a USB mouse | [USB and the startup disk](surface-m5.md) |
| M6 | Battery, touch, brightness, Wi-Fi; Bluetooth finds devices | [Battery, touch, Wi-Fi and Bluetooth](surface-m6.md) |
| M7, r1–rc5 | A first way to use the GPU, with commands of our own. Dragging reached 1.1–2.0 FPS, and it was given up | [GPU, display and startup time](surface-m7.md) |
| rc6–rc14 | The second way, through Mesa's Turnip: pictures drawn off-screen are exact | the same |
| rc15–rc21 | WindowServer on the GPU since rc18, the Dock right since rc20 | the same |
| rc22–rc27 | Dragging at 59.3 FPS on average, apps on the GPU, no more freezes | the same |
| rc28–rc32 | A driver of its own for each device. The display is lit after 33–36 s instead of 41 | the same |
| M8 | Sound and cameras: started on a branch, not merged and not in the table of what works | none yet |
