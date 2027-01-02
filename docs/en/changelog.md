# Changelog

[简体中文](../zh-CN/changelog.md) · **English**

A version is `<macOS version>-<our port's version>`, for example `27.3-0.0.1`.

- The first part is the macOS that the version is built for and tested with. It changes only when we move to another macOS.
- The second part is ours. Every version that goes to the Surface gets a new number, also if it turns out not to work.
- The newest version is on top. Each entry says what changed, what was measured on the Surface, and what is not known. Something checked on a Mac alone is marked as such.

## 27.3-1.2.3 (2027-01-03)

**New: the factory sound, a switch in the control center, off to begin with. Repaired: no Wi-Fi after a sleep.**

- **Factory sound**: the built-in speakers play as the Surface was tuned when it was made. The equaliser, the compressor in groups of bands and the limits are our own code.
  - `drivers/audio/factory` reads the values on the machine itself, in its own Windows. They stay on the machine and are not in this repository. Without them, or with some that are not right, it is the original sound.
  - Every start begins with the original sound; the control center (0.5.0) remembers the choice and sets it again after the login. The switch is `debug.surface_sound_factory`.
  - The protection is as it was [tests on the host]: the cut below 120 Hz, 12 dB more at the most, nothing below 300 Hz louder than with the original sound, the ceiling of -0.5 dB. The loudness that the maker adds on top is left out, for we cannot see the heat and the travel of the speakers.
  - By calculation it is 3 to 5.5 dB quieter than the original, with less bass [model]. The user has listened to it on the Surface and likes it.
  - Once the values have been read, Windows is no longer needed: keep `factory.dat`, and `install.sh` puts it back later.
  - The unit of the values and the meaning of the compressor's entries are inferred.
- **Our own correction of the speakers goes no further**: side by side the original sounded better and the corrected one dull. The code is still there and stays off.
- **Wi-Fi** [tests on the host]:
  - The radio goes off before a sleep, and comes on and connects again behind it. Until now it went to sleep with the old connection.
  - If there was no time to switch it off, that is done first after the wake and not left out.
  - Without a connection 45 seconds after a wake, the radio goes off and on once more, twice at the most.
  - The journal says what the radio did around each sleep; `debug.surface_wifi_wake` has the last one.
- **Measured on the Surface** [one start, without a sound]: the sound plug-in took the factory values; with a silent stream 194560 samples went through them in 4 seconds with the switch on, and none with it off; all eight checks of the microphones' and speakers' pace were good, and the sound service noted no overload. Wi-Fi connected after the start as before, and the control center 0.5.0 opened by itself after the login.
- **Check after the start**: 127 seconds after the start nothing was wrong and there was no crash report; all 240 pictures of the test film were right.
- **Not known**: whether Wi-Fi comes back by itself after a long sleep. This version has not slept on the machine yet.

## 27.3-1.2.2 (2027-01-03)

**New: the old and the new sound can be compared at the same loudness.** The correction of the speakers is still off.

- **The same loudness**: for the comparison the old sound is turned down to the loudness of the new one, never up. The louder of two sounds always seems the better one. `debug.surface_voice=16` is for the comparison only and does not outlast a restart; 0 is the old sound as it was, to the last bit [tests on the host].
- **More of the correction** [model]: what is too much is taken away nearly whole, and missing low tones are added as far as the limits allow. In the model the sound is within 2 dB of the aim from 350 Hz to 5 kHz; it was up to nearly 5 dB off. Narrow holes are not filled.
- **The values have one more number**: the driver, the sound plug-in (1.6) and the measuring tool have to be of the same version. If they are not, the values are refused and the sound stays as it was.
- **The first measurement** [measured on the Surface with its own microphones, once, volume at 69 %]:
  - The left and the right speaker move together; neither is connected the wrong way round.
  - 2.5 to 4 kHz is 9 to 17 dB above the aim, and 160 to 315 Hz is 15.1 dB below 1 to 4 kHz. That fits a sound that is dry and without low tones [inferred].
  - With the correction on, the second gap shrinks to 9.5 dB. What changed is within about 0.5 dB (root mean square) of what was worked out.
  - Below 250 Hz the tones were only just above the noise of the room, so the figures there are not exact. Music is about 7 dB quieter by calculation; how good it sounds is for the ear to judge.
- **Check without sound** [measured on the Surface, one start]: in eight orders of beginning, speakers and microphones move 47684 to 47975 frames a second, the longest gap is 15 ms, and the sound service noted 0 overloads.
- **Check after the start**: 0 faults two and a half minutes after it, and no kernel crash; one known note about graphics memory.
- **Still open**: Wi-Fi did not come back after a sleep of 6 minutes, so the machine still does not go to sleep by itself on the charger.

## 27.3-1.2.1 (2027-01-03)

**Repaired: the limits of the speakers' correction have no holes any more, and a change loses no sound.** The correction is still off.

- **The limits** [tests on the host]:
  - Some very narrow sections on top of each other used to get through between the places that were looked at. Now a side has 8 sections and a Q of 2 at the most, and everything from 0 to 24 kHz is looked at.
  - Of 6000 sets of values made to be just at the limit, the highest lifts by 5.99 dB, and by 0.007 dB below 150 Hz.
- **Changes** [tests on the host]: a change of values always takes 20 ms and no longer loses a piece of the sound. Writing the same values again is no change.
- **The correction of second harmonics** [tests on the host]: the chip switches it on only once the plug-in has taken the values. If only one side is on, it is taken back.
- **The tool for measuring** refuses to begin, or gives no values, when the volume is below a third, when the picture is not upright, or when the measurement is not whole.
- **Measured on the Surface** [one start, without sound]: the sound plug-in is 1.5. In eight orders of beginning, speakers and microphones move 47737 to 48122 frames a second, the longest gap is 15 ms, and the sound service noted 0 overloads. A set of values for trial was taken and the chip switched its correction of second harmonics on; then the old sound was put back. What the values do to the sound is not measured yet.
- **Check after the start**: 0 faults two and a half minutes after it, and no kernel crash; one known note about graphics memory.
- **Still open**: after a sleep of 6 minutes Wi-Fi did not come back until a restart. The cause is being looked for, so the machine does not go to sleep by itself on the charger for now.

## 27.3-1.2.0 (2027-01-03)

**The speakers can now be corrected with measured values. The correction is off when this version is installed, and everything sounds as before; it goes on once it has been measured, heard and liked.**

- **New** [tests on the host]:
  - An equaliser, the polarity and the level of each side. Their values are loaded while the system runs; no new version is needed for them.
  - A limiter in three bands (divided at 400 Hz and 2500 Hz), so that loud bass no longer turns the voices down with it.
  - Dither when the sound becomes 16 bits; and the amplifiers' correction of second harmonics can be switched on.
  - A change of values goes through silence, without a crack. With the picture on its head the corrections go with their speakers.
- **The protection is as strict as before** [tests on the host]: everything below 120 Hz is still taken out, nothing below 150 Hz is lifted, no other tone by more than 6 dB, the ceiling stays at -0.5 dB and the amplifiers' gain is the same. Values that are not right are refused as a whole.
- **Repaired** [tests on the host]: the limiter's counter had only 32 bits, so after about a day of sound without a break there was a moment without a limit. That was so since 27.3-0.1.14; now it has 64 bits.
- **The tool for measuring**: `userspace/soundcheck`. It measures both speakers with the built-in microphones, works the values out on the Mac, measures again to check them, and lets somebody compare old and new without knowing which is which. The recording stays in memory; it is neither kept nor sent.
- **Measured on the Surface** [one start, a test without sound, eight cases]: 47709 to 47982 frames a second from the microphones, 11 ms as the longest gap while playing, no overload noted by the sound service. The plug-in's version is 1.4.
- **Not known yet**: this machine's values, and whether the corrected sound is liked. The speakers are small, so there is a limit to the bass that can be won [inferred].
- **A known problem** [measured, 27.3-1.1.25]: after a sleep of 6 minutes Wi-Fi did not connect; only a restart brought it back. The cause is not found yet. The longest sleep before that was 62 seconds.
- **Health check** [measured]: no faults, no crash.

## 27.3-1.1.25 (2027-01-03)

**Repaired: the microphones no longer lose sound, and playing begins without a gap.**

- **The cause** [measured, and compared with the code of macOS 27.2's sound service]: the sound service of macOS 27.3 has 24 MHz written into it as the beat of the system's clock; this machine's beats with 19.2 MHz. Our sound plug-in used to call its clock stable. So the service began with its own wrong figure and started again each time that the two did not fit.
  - Microphones: a new beginning every 1.2 seconds, and about 18 % of the sound was lost.
  - Playing: in the first second of each sound, about 62 ms without any sound data.
- **What changed** [tests on the host]:
  - The plug-in does not call its clock stable any more, and tells whoever begins of two beats, one after the other. The service reckons the right rate from them. The plug-in's version is 1.2.
  - The driver's first beat came about 60 ms too early. Now it is counted from the last piece that has really been done.
- **Measured on the Surface** [one start, a test without sound, eight cases]:

| | 1.1.24 | 1.1.25 |
|---|---|---|
| Frames a second from the microphones (48000 is right) | about 39700 | 47634 to 47962 |
| Longest gap while playing | about 62 ms | 11 ms |
| Overloads that the sound service noted | some | 0 |

- **Also in it, not tried yet**: taking the power from the whole GPU once the display has gone dark now follows Linux's order [tests on the host]. Until now it failed at its first step, for the register that it waited for never changes on this machine. The GPU came back by itself after the failure.
- **A known problem**: Apple's AVFAudio has the 24 MHz written into it as well. Programs that convert times with its `AVAudioTime` are wrong by a fifth, and we cannot change that.
- **Not changed**: the way the speakers sound. The equaliser comes with 27.3-1.2.0.
- **The health check** [measured]: no error and no crash.

## 27.3-1.1.24 (2027-01-03)

**Repaired: the machine really looks at the battery while it is asleep. Until now that never worked.**

- **The cause** [confirmed in the compiled code]: Apple's assembler takes everything after a semicolon for a comment, so the instruction that reads the clock was never compiled. Once asleep, the machine always believed that it was not yet time to look at the battery.
- **What changed** [tests on the host]:
  - The line is right now in both drivers that had it, the battery's and the buttons'. In the buttons' driver the mistake was there since 0.9.42.
  - At every start the clock has to be seen going before sleep is allowed.
  - If the machine has slept for more than 10 seconds and nobody has looked at the battery, the journal says `napunwatched`, and it does not sleep again in that start.
  - A new test refuses this way of writing it.
- **On the Surface** [measured]:
  - The proof at the start passed: one look at the battery took 3.3 ms, so the clock goes, and sleep is allowed.
  - Plugging something into a USB port that has rested, not tried in 1.1.23, has now been tried three times, in both ports: the port wakes in 5 ms, and the adapter and the keyboard behind it are set up. In one of the three the port had rested for 134 seconds.
  - The health check found no error and no crash.
- **Not tried yet**: sleeping on the Surface with this repair. On the charger first, then on battery.
- **A correction**: it was written here that the picture stands still for about 10 seconds after a kernel crash, before the machine restarts. The kernel has the same mistake: later than 11 seconds after the start, a crash restarts the machine at once [confirmed in the compiled code]. So "there was no pause of 10 seconds" does not show that there was no crash. The kernel has not been changed this time.

## 27.3-1.1.23 (2027-01-03)

**Repaired: once a USB port had rested, a device plugged in later was not recognised any more.**

- **The cause** [read in macOS 27.3's driver; it matches the threads that stood still on the Surface; seen once]: to let the controller of an empty port go down we used macOS's `setPowerFloor()`. That is no setting but a lock: the thread that takes it has to give it back, and ours never did. So after the first rest of a start (the ten-second trial about 70 seconds after the start is one), macOS waited for ever when it wanted to set up a new device in that port. The fault was there from 27.3-1.1.8 to 1.1.22.
- **What changed** [tests on the host, measured in part on the Surface]: the lock is not used any more, only the two power wishes that belong to the driver itself. Empty ports still rest by default. Coming back may take up to 1.5 seconds instead of 1. `debug.surface_usb_rest` and the journal have a new field, `met`: three seconds after the port came back, how many devices are plugged into it and how many macOS has set up; the old `floor` is gone.
- **Measured on the Surface** [one start]:
  - The empty port rests in the new way. Neither the trial nor the rest after it failed, and the slowest return took 5 ms. Devices that were in the other port from the start work as before.
  - The comparison on 27.3-1.1.22: with the rest switched off 6 seconds after the start, the same device in the same port was recognised.
- **The first real sleep** [measured on the Surface with 27.3-1.1.22, on the charger]: 58 seconds, woken with the power button, no crash, and the USB devices and Wi-Fi were still there.
- **Known faults**:
  - **Do not let it sleep on battery.** The look at the battery during sleep does not work, so the machine may sleep until the battery is empty, and what was not saved is lost. Apple's assembler takes a semicolon for the beginning of a comment, so the instruction that reads the clock was never compiled [confirmed in the compiled code]. This version does not have the repair yet.
  - The driver of the buttons has the same mistake. From the second sleep of a start on, the machine may go back to sleep right after it was woken [inferred, not seen].
  - The whole GPU did not go down in order the first time the display went dark. It came back by itself and does not try again in that start. The cause is not known yet.
- **Not tried yet**: plugging a device into a port that has rested, sleeping with an external display, and the shutdown at an empty battery.

## 27.3-1.1.22 (2027-01-03)

**How much the GPU is off, as `debug.surface_gpu_offstate` says it, is live now. How it goes off has not changed.**

- **What changed** [tests on the host, measured on the Surface]: `offpercent` (for how much of the time it is off) and `offs` (how often a second) are of about the last ten seconds now, also while the GPU is held on. Until now they were only renewed after ten seconds in a row in which it was allowed to go off, and with pictures close together they could be minutes old. With a still picture and no new job they keep their last value until the next job comes. The verdict in `effect` follows the same rule as before.
- **Measured on the Surface** [one start, beside a film]:
  - Over 20 seconds the counters gave 66 % and 231 times a second; what was shown was 65 % and 227.
  - The GPU's rest came on by itself about 140 seconds after the start. The GPU went from 0.99 to 0.50 W. The whole machine went from 14.3 to 13.2 W, but the first figure is from the first minute after the start, when the machine was still busy, so not all of that comes from the GPU's rest. There was no page fault and no failure, and the kernel did not crash.
- **An inference corrected**: it was thought that the GMU hardly switches the GPU off after its first start because the system's own wish for the graphics rail was still there. In the log of 27.3-1.1.20 ten registers were the same behind the first start, before the other one and behind it, so that is not the cause. The cause is not known, and the other start of the GMU behind the rehearsal stays.
- **Not tried yet**, as with 27.3-1.1.21: sleeping, the shutdown at an empty battery, and the whole GPU going down in the dark.

## 27.3-1.1.21 (2027-01-03)

**The check before the GPU goes off no longer takes a live register for a fault; sleep is allowed from the start, and the battery is looked after in it; the built-in panel has a colour profile of its own.**

- **Measured on the Surface** [two starts, the same film in both]:
  - **The GPU's rest came on by itself both times.** The rehearsal was clean 141 seconds after the first start, because in the first start of a new version it waits for the other tests, and 25 seconds after the second. No comparison showed a difference, and there was no page fault and no failure.
  - In the first start, beside the same film, the GPU took 1.01 W before it came on, the whole chip 3.22 W and the whole machine 11.5 W; afterwards it was 0.30, 2.68 and 10.6 W. This is one pair of 25 seconds each.
  - In both starts the driver showed that it can look at the battery in a sleep (`ready=1` in `debug.surface_nap`). The colour profile was taken about 6 seconds after the login. The kernel did not crash.
  - **Sleeping with this version, the shutdown at an empty battery and the whole GPU going down in the dark have not been tried on the Surface yet.**
- **The check before the GPU goes off is not wrong any more** [host]: in one start of the last version the GPU stayed on throughout because bit 0 of register `0x9e0d` had changed. Drawing in tiles leaves that bit behind, and 0 and 1 mean the same in it [Mesa's description of the registers], so it is not compared now; all other bits are, as before. In the rehearsal the GPU is never off. What changes there and comes back changes by itself, and is no evidence from then on, for four registers at the most. What changes and does not come back still counts as a fault, and the GPU stays on for that start. Once it has ended, writing 0 and then 300 to `debug.surface_gpu_off` begins a new rehearsal without a restart; what has crashed the kernel is still not tried again.
- **Sleep is allowed from the start** [host; sleeping and waking themselves were measured on 27.3-0.9.42]: until now `debug.x1e_sleep_enable=1` had to be written by hand. How long the machine waits before it sleeps is up to the settings of macOS. A dark display is locked, and waking asks for the password. In these cases the machine does not sleep, and `pmset -g assertions` shows why:
  - A new version is on trial and nobody has confirmed it.
  - It has not been shown in this start that the driver can look at the battery in a sleep.
  - A USB or Thunderbolt disk is in use. Sleeping with one has not been tried, and data could be lost; eject the disk first. The power button makes no exception.
- **In a sleep the battery is looked at every 5 minutes** [host]: the display stays dark and the system does not really wake. Without a charger, three readings in a row of 5 % or less wake the system and shut it down; it is also woken when the battery cannot be read for too long. `debug.surface_nap` says how many looks there were and what they found.
- **When the battery is nearly empty the system shuts down in the usual way first, so that programs can save** [host]: until now the kernel ended them all at once. Now macOS is asked to shut down, as if the user had chosen it. It has 90 seconds when it was woken for that, and 40 when it was awake and reached 2 %; then the kernel ends what is left. macOS wants the user to click "Allow" once, and `surface-rotation ending ask` puts the question. Without that everything is as before.
- **A colour profile for the built-in panel** [tests on the host; that it is taken is measured]: `SurfacePro13OLED.icc`, which `installer/panel_profile.py` reckons from a set of typical measurements of this model; nothing in it belongs to a single machine. The greys follow a power of 2.229. Until now the system used Display P3. `devices.sh` installs it, and `surface-rotation` chooses it once in each user's session, unless the user has chosen another one. `surface-rotation color before` goes back to the one from before, and `color ours` takes it again. The profiles that come with Windows are Microsoft's; they are not used and not in this repository.
- **Not known yet**: whether the colours look more accurate, which nobody has compared; what the machine takes asleep, whether macOS shuts itself down behind a locked screen, and whether the machine can sleep with an external display.

## 27.3-1.1.20 (2027-01-03)

**What a Mac saves power with by default is on by default here as well; and the GPU goes off between two pictures by itself after a start, but for a check that is wrong now and then and keeps it on for that start.**

- **Measured on the Surface** [two starts, the same film in both]:
  - **In the first start the GPU's rest did not come on.** In the second comparison of the rehearsal register `0x9e0d` (pipe 1) went from `10010000` to `10010001`. The driver took that for a fault and left the GPU on for the whole start, at 0.90 to 0.99 W. Writing 0 and then 301 to the switch did not start it again. In the logs of 27.3-1.1.19 the same bit changed 15 times while the GPU worked as usual, so the verdict was wrong [inferred]; the next version repairs it.
  - **In the second start it came on by itself.** The rehearsal was clean 25 seconds after the start, and from then on the GPU was off for about 64 % of the time, 221 times a second. In six and a half minutes it woke 72189 times, with no page fault and no failure. The GPU took 0.46 to 0.52 W, and the whole chip 2.8 to 2.9 W instead of 3.2 to 3.3 W. The whole machine took 11.0 to 11.5 W in both starts, without a difference that could be seen.
  - The variable refresh rate passed its own test 36 seconds after the first start. The rest of the empty USB ports had no failure and took 5 milliseconds at the most to end. The idle clock came on by itself after about a minute. The kernel did not crash.
  - Not measured yet: the whole GPU going down in the dark, plugging something into a USB port at rest, and the speed of Wi‑Fi with its rest on.
- **The GPU's rest takes effect after a start** [measured, see above; in the first start the wrong verdict kept it away]: the last version told the GMU at its very first start that it may switch the GPU off, and it agreed and hardly ever did. Now it starts as usual; the rehearsal compares the registers five times, and only then, in a pause without work, the GMU is started once more and told. Why the first start is different is not known; the log keeps ten registers from before and after (`off facts`).
- **What counts is how often it goes off, not what the state says** [host]: this is looked at every ten seconds. Less than a fifth of the idle time twice in a row is `NO EFFECT` in the log and another start of the GMU, three at the most. `debug.surface_gpu_offstate` has `effect`, `offpercent`, `offs`, `noeffect` and `again` for it.
- **The processor no longer spins while the GPU wakes** [host]: the GPU takes 0.2 to 0.25 milliseconds to come on, and it was asked every ten microseconds. Now there is a short wait in between; the switch is `debug.surface_gpu_off_nap`, 150 microseconds after every start.
- **In the dark the whole GPU goes down with its firmware, by default** [host]: until now it was either this or the rest between two pictures. Now it goes down when the display is dark and nobody has had a job for two seconds, and with the display lit the rest between pictures goes on; the switch is `debug.surface_gpu_off_dark`. If it does not go down in order, it is not tried again in this start, and the rest between pictures is not touched. Besides, a picture that stands for more than a minute no longer counts as "nothing could be proven", which ended the rest.
- **Holding the power button no longer ends the GPU's rest** [host]: until now one start that ended without a word while it was on was enough for the whole version. Now the next start asks why. If the kernel crashed while a processor was at a register of a GPU without power, it stays on; any other crash counts for nothing; and an end that nobody can explain has to come three times in a row.
- **The refresh rate goes down with what is shown, by default** [measured on 27.3-1.1.19, switched on by hand]: `debug.surface_follow` is 1 after every start, and the panel runs between 30 and 120 Hz. The display made no error in four tests. The difference in late pictures and in power is smaller than the error (0.40 ± 0.54 percentage points more late ones in a film of 60 pictures a second), and scrolling has to be measured again, for its parts differ too much among themselves. Beside a film the panel was below 120 Hz for only 43 to 47 % of the time, because every 0.53 seconds there were two pictures more, like a blinking text cursor [inferred]. In this version that no longer ends the slow refresh; in the model a film of 60 goes from 92 refreshes a second to 62 [host]. Each version proves it once, as a rule in its first start and before the desktop is there, or later if there was no moment for it then, and only a real fault of the display ends it for good.
- **The controller of an empty USB port rests, by default** [measured on 27.3-1.1.19, switched on by hand]: `debug.surface_usb_rest` is 1 after every start. It woke within 5 milliseconds at the most and never failed, and a port in use is left alone. Plugging something into a resting port has not been tried.
- **The Wi‑Fi radio rests with the display lit as well, by default** [the rule was tested on the host; a radio that always rests was switched on by hand on 27.3-1.1.19 and the connection held; the speed was not measured]: once a connection has stood for half a minute, the radio rests between packets after 3 seconds (10 in the dark) with fewer than 20 packets a second, and stays awake again about a second after there are more. The price is that the first answer after a silence comes about 120 milliseconds later [measured on 27.3-1.1.6 in the dark]. `debug.surface_wifi_rest` is 2 after every start; 3 rests in the dark only, as before; 0 never, 1 always, -1 as macOS wants it.
- **Light work stays longer with the slower cores, by default** [measured on 27.3-1.1.19]: `debug.surface_quiet_stay` is 1 after every start. Beside a film the faster group takes 200 ± 131 mW less and the slower one 82 ± 39 mW more, without a picture less.
- **Cores without work go to the lowest clock, by default** [switched on by hand on 27.3-1.1.19, five minutes without a missed wake]: `debug.surface_idle_clock` comes on by itself about a minute after the start and reads as 0 until then.
- **The SAM, the buttons and the sound wake the processors less often** [host]: on this machine even a very short delay puts a thread to sleep and wakes it again. Now it watches the clock instead. With a still picture the model has the SAM at 4 wakes a second instead of 124 and the sound's thread at 10 instead of 111. The switches are `debug.surface_sam_pace`, `surface_buttons_pace` and `surface_audio_pace`, 1 after every start; 0 is the old way.

## 27.3-1.1.19 (2027-01-03)

**The GPU switches itself off between two pictures, now by default, but in this version that does not really take effect after a start; a full GPU log no longer loses the GPU; and work in the background no longer pulls the clock up.**

- **Known fault: what is switched on by itself after a start does next to nothing** [measured on the Surface, 10 to 12 seconds each, the same film]: the state says that it is on and without an error, but the GPU goes off only 4 to 5 times a second, for less than 2 % of the time, and still takes 0.95 to 1.07 W. Once the GMU has been started anew (write 301 to `debug.surface_gpu_off`) it goes off 221 times a second, for 62 % of the time, and the GPU takes 0.55 W; the whole chip goes from some 3.3 W to 2.9 W. The cause is not known yet; the next version is to repair it.

- **`debug.surface_gpu_off` is 300 after every start** [measured on 27.3-1.1.18]: after 300 microseconds without work the GPU goes off, and it comes back with the next job. Beside one film the GPU takes 0.40 W instead of 0.69 W, and the whole chip −0.27 ± 0.11 W. It begins in two steps: some 15 seconds after the desktop has appeared the driver rehearses (the GPU stays on and its registers are only compared), and only after five comparisons without a difference does it really go off. Otherwise it stays on for the rest of the start and the log says why. After any hang of the GPU it stays on for the rest of the start as well, and in the performance mode always. Writing 0 ends it; with the start argument `surface_gpu_off=0` the GMU never hears of it.
- **The GPU stays on while pictures are tight** [host]: when a picture comes at every refresh and one of them has taken more than 70 % of it, the GPU is left on until there has been none for a tenth of a second. This is for Mission Control, which had 2 to 4 percentage points more late pictures with the GPU going off on 27.3-1.1.17. The switch is `debug.surface_gpu_off_steady`, 1 after every start.
- **A full log no longer loses the GPU** [reproduced and repaired on the host]: a line that did not fit into the log counted as a step that failed, and the GMU could never start again. In ordinary use the log is full after about two hours, and from then on a GPU that hung once could not be brought back. That has been so since 27.3-0.8.2, whether the GPU goes off or not. Now the log only tells once the GPU works for programs; it goes on in two more files in turn; and a start that fails is made again up to three times, with the power off for 5, 50 and 250 milliseconds in between.
- **Work in the background has a limit** [measured on 27.3-1.1.18]: `debug.surface_background` is 1500 MHz after every start and holds only for threads in the background that nobody waits for. Beside a film, with one such thread filling a core, the whole machine takes 11.9 W instead of 15.5 W. The price: with nothing else to do such work takes up to 2.7 times as long.
- **Longer work (utility) asks for 2841 MHz at the most** [chosen from the measured cost of each clock; its effect has not been measured]: the switch is `debug.surface_utility`, and 0 takes the limit away. Above 2841 MHz the faster cores need clearly more energy for the same work. Both limits hold in the saving mode too, and not in the performance mode.
- **Two switches that are off at the start** [host]:
  - `debug.surface_quiet_stay`: with little to do the work stays longer with the slower cores, and the faster group is left after 150 milliseconds without need instead of 600. In the model the processors take some 13 % less beside a film.
  - `debug.surface_film_floor`: on 27.3-1.1.18 it was in force only some 45 % of the time, because every file that was read and every burst of 16 milliseconds was followed by a second of waiting. Now only a hand and a time without pictures are. In the model it costs more than it saves by itself, so it stays off.
- **The idle clock** [host]: `debug.surface_idle_rest` is 1 millisecond instead of 2, because on the Surface no group of cores ever rested for 2 milliseconds. The idle clock itself is still off.

## 27.3-1.1.18 (2027-01-02)

**With little to do the slower group of cores does the work, now by default in the balanced mode; the cause of the page faults with the GPU off between two pictures is found; and USB wakes the processors less often with a dock plugged in.**

- **`debug.surface_quiet` is 2 after every start** [measured on 27.3-1.1.17]: with little to do the slower group of cores works and the faster one rests. Beside a film the whole machine went from 12.67 W (0) and 11.79 W (1) to 11.12 W (2), the processors from 1.96 and 1.08 W to 0.68 W; late pictures were 1 of 10702, 0 of 8632 and 0 of 8626, and programs start as fast. Dragging is measured below; scrolling and touch have not been measured with it. Writing 1 or 0 brings the former rules back.
- **The cause of the page faults at 0x10140** [host]: the command processor has two halves, BR and BV. Once the GPU has switched itself off and come back, BV writes time stamps into the record of the ring at the end of a list of commands, but nobody had ever told it where that record is, so it wrote to 0 + 0x10140, which is read-only. With the GPU allowed to go off between two pictures, every submission now tells BV the address as well (`drivers/gpu/turnip/hardware/0011`, 4 words); without it no word of a submission is another than before. The cause was found on the Mac by running this GPU's microcode in Mesa's emulator; the microcode and its listing stay out of the repository. Whether the page faults are gone has to be measured on the Surface.
- **Each word written to a GPU that is off is asked for by itself** [host]: a 64-bit value was written as two words, and only once at the end was it asked whether they were taken; if the GPU woke between the two, the first half was lost. The first thing that a change of rings writes is such a value, the address of the SMMU's tables. What was not taken is written again from the beginning.
- **A GPU that is slow to wake no longer counts as one that hangs** [host]: after 50 tries the lock is let go and the next look goes on with the write; only after 100 milliseconds it has failed. If the GPU is not awake after 1 millisecond, the driver's thread has the GMU put it on. After a real failure the journal has `M7 revive failed` with the ring, the register and the time. The GPU going off between two pictures is still off by default.
- **A USB port with something in it that is quiet is looked at less often** [host]: macOS's events for transfers have no interrupt line, so a thread has to look. It did so every millisecond as long as anything was plugged in; now it is every millisecond until a second after the last thing that happened, then every 4, and every 8 from three seconds on. Whenever macOS wants something of a device, the thread is woken at once. After a pause of three seconds or more, the first event of a device that speaks first comes up to about 9 milliseconds later [calculated from the timer's slack]. The switch is `debug.surface_usb_pace`: 1 at every start, 0 as before.
- **Two new switches that save power, both off at the start** [host]:
  - `debug.surface_film_floor` (MHz): once the busiest core has done less than 1000 MHz on average for a second, nobody touches the machine and the disk is not busy, the lowest clock may be below the present 2200 MHz or so. As soon as somebody touches it, or two looks in a row (about 16 milliseconds) find heavy pictures, the former one is back. In the model the processors take 0.99 W instead of 1.08 W beside a film, and no picture comes late.
  - `debug.surface_background` (MHz): the work of threads in the background is counted by itself and may ask for no more than this clock. In the model, with one such thread filling a core beside a film, the processors take 2.4 W instead of 6.3 W. The price is that work in the background takes longer, and so does whatever in the foreground waits for it.
- **The idle clock no longer gives up by mistake** [host]: if the driver was held up while it read the cores' accounts, it believed that a core worked without telling, and the clock did not fall again until the next start. Now it takes three times in a row. This was met in the emulator.
- **Measured on the Surface** [measured]:
  - **The page faults are gone**: with the GPU going off between two pictures (300 microseconds) it woke more than 74000 times without one; on 27.3-1.1.17 there were 103 in three minutes.
  - **What the GPU going off between two pictures saves**: beside a film the GPU takes 0.41 and 0.39 W instead of 0.85 and 0.81 W, 2.1 W instead of 2.7 W while a window is dragged, 2.8 W instead of 3.1 W while a page scrolls, and 2.1 W instead of 2.7 W with Mission Control. Late pictures in Mission Control went from 9.8 and 10.1 % to 11.9 and 13.5 %. In 30 short pairs the GPU took 468 ± 11 mW less, but the whole chip only 44 ± 73 mW, and nothing can be seen at the whole machine; three films were playing at the same time. Measured again with one film (five windows of 22 seconds each, on and off): the GPU takes 0.40 W instead of 0.69 W, the whole chip 2.66 W instead of 2.93 W (−0.27 ± 0.11 W), and the whole machine −0.34 ± 0.36 W.
  - **Once the GPU's log is full, the GPU can be lost**: in a measurement `debug.surface_gpu_off` was changed about 55 times, and each change writes some 10 KB. The log ended at 524086 bytes (the limit is 524288), and at the next change about 8 seconds later the driver gave the GPU up: the picture stood still, and the window server started again every 30 seconds. A restart of the machine cured it. The cause is that a line that no longer fits into the log counts as a step that failed [from reading the code, not yet reproduced on the host]. A GPU that really hangs goes through the same code, so with a full log it would not come back either, even with the switch off. The next version repairs it; until then the switch stays off by default.
  - **`debug.surface_background=1500`** (beside one film): with one thread in the background filling a core the whole machine takes 11.9 W instead of 15.5 W, with six of them 14.9 W instead of 22.4 W. The film lost no picture. The price: with nothing else to do, work in the background takes up to 2.7 times as long.
  - What is in the foreground does not notice: new processes, data between processes, changes of threads, starting a program and calculating take the same time with it as without within 2 % (10 pairs each). So it becomes the default of the next version.
  - **`debug.surface_film_floor`** (one film, 13 groups): it was really in force only some 45 % of the time, and why is being looked at. The processors take about 0.23 W (1900 MHz) and 0.35 W (1690 MHz) less, but both are within the uncertainty; no picture was lost. It stays off for now.
  - **Dragging a window at level 2** (3 runs each at level 2 and with the saving off, the window moves by itself, 15 seconds a run): 117.7 pictures a second on average, 118.1 with it off; 1.5 to 1.8 % of the pictures were late, 1.4 % with it off. The difference is about 1 picture in 15 seconds. Dragging by hand and touch have not been measured yet.
  - **What a piece of work costs** (still screen, one thread that adds, the whole chip): the faster cores take 390 microjoules for a million additions at 2400 MHz, 399 at 2841, 492 at 3033 and 813 at 4000; the slower ones about 300 up to 2764 MHz, 418 at 3072 and 493 at 3417. Each clock was measured once. This is why the next version holds longer work in the background at 2841 MHz.

## 27.3-1.1.17 (2027-01-02)

**The second level of the processors' saving no longer goes back and forth, and the GPU's clock comes before everything else.**

- **`debug.surface_quiet=2` is steadier** [host]: beside a film it moved the work to the faster cores 30 to 60 times a minute, for a second or so each time [measured]. Now requests to the disk, or a thread that works on and on, have to be there in two looks before the work moves; they still get the clock at once. Work that draws a picture at every refresh no longer goes to the slower cores. In the model there are 51 changes a minute instead of 73, and the processors take 0.75 W instead of 0.82 W; a long calculation takes 1 % longer. The default is still 1, where a single request to the disk no longer wakes the slower cores either.
- **If a core does not answer for 100 ms while the processors' clocks are tried at the start, its group goes back to the level of the start** [host]; before, it stayed at the one that was being tried. A late answer no longer counts as the one to the next question either. This was found by reading the code and was never seen on the Surface.
- **When a job comes after the GPU has rested, the driver raises the clock first and does everything else after that** [host]. `debug.surface_gpu_pictures` has `lifted=`, `seen=` and `set=` now: how long it took, in microseconds, from the job being handed in until the driver saw it and until the firmware had answered.
- **Why the clock of a group without work does not fall can be seen now (`debug.surface_idle_clock`, still off by default)** [host]. On 27.3-1.1.16 it did not fall once beside a film [measured]. `debug.surface_idle_seen` has the longest time each group had no work, how long those times are, and how often each core said that it has none or some; `debug.surface_idle_rest` changes how long a group must have been without work (200 to 20000 microseconds, 2000 by default and again after a restart). A core that does no work and still counts as one that does is asked again.
- **A crash of the kernel leaves its record again.** Since 1.1.10 the record includes the lines of the journal that were not on the disk yet, and asking for their place took a lock; in a crash that is a second crash, and not a word was written [emulator]. This is why the crash of 1.1.14 left none [inferred]. Now the place is found at the start, and if the record itself crashes, the second attempt writes only what is there. An ordinary crash, one in a driver's thread with interrupts off, and one in the record itself all left a record in the emulator; it has not been tried on the Surface.
- **The GPU going off between two pictures (still off by default):** [host]
  - With 600 microseconds 27.3-1.1.16 took the GPU for hung after 6 seconds, started it anew and gave the switch up. The reason: the write that wakes the GPU was given again up to its limit of about 2 milliseconds and still not taken [measured]; whether the GPU was slow to wake or did not wake could not be told [unknown]. The limit is now about 4 milliseconds, and if it happens again `hungus=`, `hungpower=` and `hungstate=` tell the two apart.
  - One wake in a hundred takes 1 to 2 milliseconds. Inferred: a change of the clock told while the GPU is off is carried out only when it wakes. Now the GPU is kept awake for it.
  - **A correction to 27.3-1.1.16:** there are page faults while the switch is on. The command processor writes to 0x10140, in the read-only page of zeros, and the write is lost. The journals of 1.1.14, 1.1.15 and 1.1.16 have them, those of earlier versions and with the switch off do not [measured]. What it wants to write and whether anything is missing is not known, so this switch cannot become the default. `faults=` and `faultat=` count them.
  - A machine that sleeps while the GPU is off: 2570 moments tried in the model, all fine; not tried on the real machine.
- **Measured on the Surface** [measured]:
  - **The GPU going off between two pictures** (300 microseconds, beside a film, on for 194 seconds): the GPU takes 0.46 and 0.45 W instead of 0.91 and 0.97 W, the whole chip 3.25 and 3.32 W instead of 3.55 and 3.67 W, and the GPU is off for 67.8 % of the time. The whole machine takes about 12.1 W; in only two pairs no difference can be seen. While a window is dragged, a page scrolled or Mission Control opened, the GPU itself takes 0.3 to 0.6 W less too, but the figures of the whole chip go up and down and show no steady difference; in Mission Control 12 to 13 % of the pictures come late instead of 9 to 10 %. All 27 comparisons of the registers were equal, and nothing hung.
  - **The second level of the processors' saving** (beside a film; five times with the saving off, four times each level, the middle values): the whole machine takes 11.1 W, 11.8 W with the first level and 12.7 W with the saving off; the processors take 0.68, 1.08 and 1.96 W. No picture came late with either level, and starting a program and calculating take the same time as with the saving off within 3 %. Dragging, scrolling and touch have not been measured with the second level.
  - **The page faults are still there**: 103 in the same time, again at 0x10140, so the switch stays off by default. A possible reason: a 64-bit address is written as two words, and only once at the end is it asked whether they were taken; if the GPU wakes between the two, the first half is lost [inferred]. The next version asks after every word.
  - **Still 1 % of the wakes are slow** (202 of 19902 took 1 to 2 milliseconds, the longest 1.83). What is inferred above about the change of the clock is wrong: the GPU is awake before such a change now, and the share is the same. The reason is not known.
  - **The GPU's clock**: on average the driver sees a job 4 microseconds after it came, and the firmware has answered after 99; the slowest took about 3.1 milliseconds.
  - **`debug.surface_idle_clock` saved nothing that can be seen and stays off.** Raising the clock takes about 0.15 milliseconds from the request until it is there, and the cores themselves stand still for about 0.2 microseconds. Beside a film the faster cores are without work together for 0.5 to 1.25 milliseconds at the longest: with limits of 2000 and 1000 microseconds the clock did not fall once, with 500 it fell about 240 times a second, for 5.5 % of the time. With a still picture it is at its lowest for 34 to 37 % of the time with 1000 microseconds and for 56 % with 500, and the whole machine takes 5.0 to 5.3 W with every setting.
  - With a still picture the kernel wakes about 1490 times a second. Its busiest thread is one of USB: with a dock plugged in that has a keyboard and a video adapter it looks every millisecond; an empty socket is looked at every 20.

## 27.3-1.1.16 (2027-01-02)

**While the GPU may go off between two pictures, its registers are compared all the time, no longer only once.**

- **Correction to 1.1.14:** it gave up after 2049 times, but this does not show that the first 2000 were good. The old code stopped comparing after the first time that all was the same, so each of the first two runs compared only once [reckoned]. Nor can the giving up be called a false alarm: the register that differed (0x9e64) is in the list of those to be restored, and all of the last four comparisons differed [source, measured].
- **Now it compares for as long as it is on** [host]: every second at first, every 30 seconds after 60 times, and it gives up after four differences in a row. It also gives up if no comparison came about in a minute, and does not take that for a good sign. Every register that differs goes into the journal, with its pipe, its number and the values before and after.
- **`debug.surface_gpu_offstate` says more** [host]: `wakein=` sorts the times it takes to wake into eight steps, `talked=` says how often the firmware was busy with something else during the slow ones, and `restms=` is the time it was really off. The old `offms` is too low.
- Confirmed on the Surface [measured], beside a film:
  - **The registers are all right.** With `debug.surface_gpu_off=300`, really off, they were compared 86 times and never differed; the GPU woke about 21,000 times and did not give up.
  - **Beside a film the GPU takes 0.36 to 0.40 W instead of 0.80 W.** It is off for about two thirds of the time, and there are still 119 to 120 pictures a second. While dragging, scrolling and in Mission Control it takes 0.4 to 0.6 W less, with the same pictures. The whole machine took less both times (11.4 and 11.9 W against 12.4 and 12.5 W), but two runs are too few for a figure.
  - The price: the first job after a rest mostly takes 0.4 to 1.5 ms longer (one of six kinds did not). Waking takes 0.25 ms as a rule, but 1 to 2 ms once in a hundred times or so; the cause is being looked for.
  - **It cannot stay on yet.** Six seconds after the value was changed to 600 microseconds, the rings reported a failure; the driver brought the GPU back in 52 ms and turned the switch off by itself. The machine did not restart and the pictures went on. The cause is being looked for.
  - `debug.surface_idle_clock=1` was on twice for 20 seconds beside a film, and no clock fell, with `debug.surface_quiet` off as well.
- Still 0 at the start. The core is unchanged [host].

## 27.3-1.1.15 (2027-01-02)

**Repairs the switch that made the machine restart in 1.1.14.**

- **`debug.surface_idle_clock=1` no longer stops the kernel.** The other cores are now called with a proper parameter, and again, up to 5 times, if one has not taken the call. A second reading found more, repaired as well: after off and on again a word of the last round does not count in the new one; the function goes on after a sleep that was called off; a clock that could not be set is set again at the next look. Each has a test [host].
- **`debug.surface_clock_first` goes strictly step by step**: of two who write at once only one counts, and a step does not pass while the cores are too warm or their clock was not measured.
- **The GPU off between two pictures (`debug.surface_gpu_off=300`): the registers are compared after waking only while there is no job** [host]. 27.3-1.1.14 compared them beside a job as well, and a change of rings makes the registers of the 3D pipes 0 for a moment (measured in 27.3-0.0.19). So that time it probably gave up for nothing [inferred]; another run on the Surface has to confirm it. A comparison that a job comes into does not count. `debug.surface_gpu_offstate` now also has `which=`, all registers that differ, and `spoilt=`, the comparisons that did not count. Still 0 at the start.
- **The whole GPU off for a dark display (`debug.surface_gpu_off=2`): two mistakes found and repaired** [host]. If the driver ended exactly between two looks, a program got a GPU without power; and the mark that somebody waits for the GPU was cleared by the next sleep, so that this program waited 0.1 s longer. A test now goes through the steps of up to five threads in every order, 2.5 million states, with the driver's own code. It covers the order of the steps, not the reordering a processor does. This value has never been on on the Surface; leave it alone in 1.1.14.
- Both switches are still 0 at the start.
- Confirmed on the Surface [measured]:
  - `debug.surface_idle_clock=1` was on for 4 and for 9 seconds, and the machine did not stop. But beside a film no clock fell even once; the cause is being looked for, so it saves nothing yet.
  - The GPU off between two pictures: it woke 25860 times and did not give up. Beside a film the GPU takes 0.39 to 0.42 W instead of 0.58 to 0.66 W, a smaller saving than with 1.1.14; the whole machine took 9.9 to 10.4 W without it and 10.2 to 11.1 W with it, so no difference can be told. Dragging, scrolling and Mission Control look the same as without it. A job of 2 ms after a rest takes 2.96 ms instead of 1.89. This version compares the registers only once each time it is switched on, so it cannot be said yet that they are all right.
- The core is unchanged [host].

## 27.3-1.1.14 (2027-01-02)

**The fourth batch for a more economical balanced mode: a group of cores without work can fall to its lowest clock at once, the disk stays out of its deep rest while somebody uses the machine, and the whole GPU can be taken down while the display is dark. The first and the last are new switches, off at the start.**

- **Cores without work fall at once**, `debug.surface_idle_clock`, 0 at the start. Until now the driver looked every 8 ms; now the scheduler tells it of every change of a thread. When the last core of a group goes idle the group falls to its lowest clock, and the first core with work brings the clock back. Only in the balanced mode. On the model the processor takes 0.54 W instead of 0.60 W while a film plays [host]. `debug.surface_idle_seen` shows how often it happened.
- **The slower group's clock can be set without a message, too**, `debug.surface_clock_first`, 0 at the start and switched on a step at a time: 1 only reads, 2 writes the level that is in use already, 3 writes another one. Before each write a word goes to the disk, so that after a machine that stood still the next start does not try again.
- **The disk takes only its light rest while somebody is there.** The deep rest is allowed 10 seconds after the last touch, key or movement of the pointer, and the first touch wakes the disk beforehand. Opening a program then no longer waits some 30 ms for it; the price is 45 mW at the most [inferred]. Keys of the keyboard cover and programs that start by themselves do not count. `debug.surface_disk_rest` has a new value 4: the deep rest always, as in 1.1.13.
- **An empty USB port at rest** is looked at less and less often, from every 50 ms to every 500 ms. `debug.surface_usb_rest` is still 0 at the start.
- **The whole GPU goes down while the display is dark**, the new value 2 of `debug.surface_gpu_off`: after 2 seconds without a job, and it is started again for the next one, which should take 30 to 40 ms [inferred]. 0 at the start, never tried on the machine yet; it can save about 0.1 W at the most [inferred].
- **Beside a film another program's first job for the GPU no longer runs at the low clock to its end.** "150 ms without a job" was counted for all programs together, and a film hands in jobs all the time, so nobody else ever had such a rest: half a millisecond of work took 0.95 to 1.75 ms [measured, 1.1.10]; that this is why was read in the code [inferred]. Now each program's own rest counts.
- **The rehearsal of the GPU's switching off (`debug.surface_gpu_off=1`) counts who was there**: what let each access through, and the registers that are checked after a real one are compared 17 times. Until now it could say that nobody was refused, but not whether anybody had come.
- The core is unchanged [host].
- **Do not switch `debug.surface_idle_clock` on in this version**, and leave `debug.surface_clock_first` alone. Writing 1 stops the kernel at once: the driver calls the other cores with an empty parameter, which the kernel does not allow [source]. It was written once on the Surface, which restarted within seconds [measured] and left no crash record; why there is none is not known. Both are 0 at the start, and this code does not run then. Repaired in 27.3-1.1.15.
- Confirmed on the Surface [measured]:
  - **The GPU really went off between two pictures** (`debug.surface_gpu_off=300`, for the first time). Beside a film it was off for 53 % of the time; the GPU took 0.46 W instead of 0.97 / 0.89 W (once before and once after), the whole machine 10.58 W instead of 11.24 / 10.98 W, and the film ran at 119.8 pictures a second. While a window is dragged or a page scrolled it is off for less than 2 % of the time. It wakes in 0.25 ms on average and 1.8 ms at the longest, more than the 1 ms that was set as the limit. After 2049 times the driver found a register that was another after waking (0x9e64, 0 instead of 2) and gave up by itself; the GPU went on working. So it is still 0 at the start.
  - The rehearsal before it was clean both times: no access without permission, and all 17 comparisons the same.
  - Beside a film, half a millisecond of GPU work of another program after a rest takes 0.67 ms without the saving and 0.68 ms with it: repaired. Two milliseconds of work take 2.50 ms instead of 1.83, still 37 % longer; with 8 ms no difference can be told.
  - **The disk's rest, light and deep, saves 0.14 W**, between 0.06 and 0.23 W: still desktop, whole machine 6.1 W, 20 blocks with the switches taking turns. The empty USB port's rest gave 0.07 W, between −0.04 and 0.18 W, so it cannot be said yet that it saves anything. What the deep rest adds to the light one was not measured by itself.

## 27.3-1.1.13 (2027-01-02)

**The charge limit that is set in macOS reaches the Surface's controller from the start on.**

- **The charge limit no longer has to be switched on by hand.** `debug.surface_charge` is 1 at the start. The system asks only twice after a start and not again once it is refused; now the driver waits up to 3 seconds for the SAM before it answers. What was written is read back, up to 8 times, 50 ms apart.
- Good to know: with the limit on and more than 80 % in the battery, it is emptied down to 80 % first, also on the charger [upstream docs]. If macOS has no limit and the system says so at the start, a limit that was set in Windows may be switched off [inferred]. With `debug.surface_charge=0` the SAM is told nothing any more.
- **When the video unit's firmware fails, its last messages are kept in the journal**, so that the cause can be seen the next time.
- The core is unchanged [host].
- Confirmed on the Surface [measured]:
  - Six seconds after the start the 80 % that is set in macOS was with the SAM, which took it and read back 80 %, without an error. After that the battery was emptied with about 1.2 A, on the charger. About 45 minutes later it was down to 80 % and stopped there: the charger feeds the machine, no more than 2 mA go in or out of the battery, and the system says that it is not charging. It works the same in 27.3-1.1.14 and 1.1.15.
  - On a still desktop both groups of cores are at 902 MHz for 93 to 98 % of the time (two looks of 12 seconds). In 1.1.11, with `debug.surface_quiet` at 0, the faster group stayed at 4032 MHz.
  - With a film in the browser the whole machine takes 9.6 to 9.8 W (two looks of 15 seconds). It ran from the battery then, so this is not directly comparable with the 10.4 to 12.7 W measured on the charger before.
  - The disk's rest and the USB port's rest, each by itself, beside a film, three looks of 25 seconds each: neither 9.81 W (9.67 to 10.09), the disk alone 9.72 W (9.66 to 9.85), USB alone 9.84 W (9.68 to 10.11). One and the same setting differs by 0.4 W, so this cannot tell what either saves; one look on 1.1.12 had shown 0.38 W for both together, which was not seen again.

## 27.3-1.1.12 (2027-01-02)

**The third batch for a more economical balanced mode: the rules by need of the processor and the GPU are on by default; the charge limit that is set in macOS can reach the Surface's controller; the GPU may switch itself off between two pictures, which is in the code and off at the start.**

- **Both rules by need are on.** `debug.surface_gpu_ease` is 100 and `debug.surface_quiet` is 1 at every start. What they gave is written at 1.1.10 and 1.1.11.
- **The charge limit.** "Charge to 80 %" in macOS's settings had no effect, for the battery is charged by the Surface's own controller (SAM). Now the system can hand the limit to us, and we tell the SAM. It takes 50 to 80 percent and nothing else; macOS's 85, 90 and 95 are honestly refused. The switch `debug.surface_charge` is 0 at the start: the SAM is only asked how it charges. With 1 it is told. Others have measured on machines of this kind that above the limit the battery is emptied down to it, also on the charger; the SAM may keep the limit when the machine is off, and then it counts in Windows, too. Switching the limit off in macOS takes it back.
- **The GPU switches itself off between two pictures** (Linux calls it IFPC), `debug.surface_gpu_off`, 0 at the start, and never tried on the machine yet. Touching a register of the GPU while it is off may stop the whole machine, so every access goes through one check; 1 is a rehearsal in which the GPU stays on and accesses that were missed are counted. With the switch at 0 one thing is different: a job that hangs is noticed up to 0.25 seconds later.
- **Ten small faults of 1.1.10 are corrected**: when the journal is written to the disk, the time to the disk's deep rest, two races between the rest of a USB socket and macOS's driver, the proof for the touch controller's rest (three taps now), and others. The deeper rests of the disk's link are read into the journal for the first time; nothing is changed there.
- The core is unchanged [host].
- Confirmed on the Surface [measured]. While a film plays in the browser:
  - The six slower cores are at 902 MHz for 97 % of the time, the six faster ones mostly at 2208 to 2400 MHz, and at 4032 MHz for 1 % (one look of 12 seconds).
  - The disk rests for 94 % of the time, 53 % in its deep rest (206 looks). The disk's rest and the USB socket's rest together bring the whole machine from 11.19 to 10.81 W (two rounds each, 30 seconds a round); the switch for the USB socket is still 0 at the start.
  - The price: after 2.5 seconds without work the median of one read goes from 1.5 to 28.9 ms, and the start of a small program from 8.6 to 36.2 ms.
- The charge limit did not take effect [measured]: the SAM answers, but the switch is 0 at the start, both of the system's questions after the start were refused, and it does not ask again. Corrected in 1.1.13.
- The rehearsal for the GPU's switching off ran once: no access was missed, but not one hold was counted either, so it does not count as passed [measured]. Really switching off has not been tried.

## 27.3-1.1.11 (2027-01-02)

**The second part of a more economical Balanced mode: the processors' clock goes up and down with what is needed, and with very little to do only half of the cores work (the switch is 0 after a start, to be measured first).**

- **The clock follows what the pictures really need.** Until now a group of cores had at least 3072 or 3436 MHz whenever there were pictures, and kept a higher clock for 300 ms once it had it; the lower floor for the battery had no effect, because it hung on another limit that is switched off. Now a group gets the clock that finishes the pictures' work in half of the time, 2200 MHz at the least, and goes down as soon as three looks in a row (24 ms) need less.
- **With very little to do, half of the cores get no work.** `debug.surface_quiet` at 1: the six slower cores rest and the six faster ones work; at 2: with still less to do it is the other way round, and only the six slower ones work; at 0: as before.
- **A burst brings everything back at once.** A program that starts, a core that stays busy, six crowded cores, much disk traffic, and a finger or pointer that moves all call the cores back and raise the clock immediately.
- **The low floor on the battery no longer switches itself off.** Until now it was off for 30 seconds whenever a core had worked without a pause four times within 2 seconds.
- Power on the model, good for comparing only [host]:

| | 0 | 1 | 2 |
|---|---|---|---|
| Moving wallpaper | 1.89 W | 1.08 W | 0.60 W |
| A new picture at every refresh | 2.59 W | 1.95 W | 1.00 W |

- On the model programs start no slower and no more pictures are late; a calculation that begins during a film starts 2 to 3 ms later, once [host].
- On the Surface, with a film playing in the browser, the mean of four or five rounds each [measured]:

| `debug.surface_quiet` | 0 | 1 | 2 |
|---|---|---|---|
| The whole machine | 12.3 W | 11.0 W | 10.7 W |
| Both groups of cores | 1.95 W | 1.06 W | 0.80 W |
| Mean clock (slower + faster group) | 3073 + 3453 MHz | 936 + 2291 MHz | 2088 + 926 MHz |
| Starting a program | 14.5 ms | 14.5 ms | 14.4 ms |
| A calculation of about 0.22 seconds | 223.2 ms | 223.3 ms | 223.4 ms |
| Changes of the cores in some 25 seconds | 0 | 4 | 16 |

- Dragging a window is the same at 0 and 1: 117.6 and 117.5 fps, 99 % of the pictures within 16.7 ms [measured]. The whole machine's figure moves by about 1 W from round to round, the cores' is steadier. 1 is on by default from 1.1.12; 2 changes too often and needs work.

## 27.3-1.1.10 (2027-01-02)

**The first part of a more economical Balanced mode: the internal disk rests deeply after one second, on the charger too, and the GPU can keep its highest clock for when something needs it (that switch is off in this version, to be measured first).**

- **The internal disk rests deeply after 1 second.** Until now it rested by itself on the battery only, and deeply after 2 seconds. Now it rests lightly after 100 ms and deeply after 1 second, on the charger too; the first minute of a start is left out. The switch `debug.surface_disk_rest` is 2 by default; 1 rests only lightly on the charger, 3 never deeply, 0 not at all. Coming back from the deep rest takes a little longer; how long is what the disk itself reports.
- **Our own journal wakes the disk less.** Until its first file was full, the devices' journal was written through to the disk every 1.4 seconds, so the disk never got to rest deeply. Figures that come at their own pace now wait and are written together every 10 seconds; everything else is written at once as before, and so is all of the first three minutes.
- **How long the disk rested can be seen.** `debug.surface_disk_now` lists how many pauses there were and how long. With `debug.surface_disk_look` on, the disk is asked which state it is in; that is for measuring only, because every question wakes it.
- **The GPU has its highest clock only when something needs it** (Balanced, switch `debug.surface_gpu_ease`, 0 after a start). The old rule went to 1350 MHz as soon as the GPU was busy for 15 % of 50 ms, and stayed there for 1.5 seconds. So a film in Safari always had the highest clock for 12 % of work, and the GPU took 0.85 W; at the saving mode's 572 MHz it takes 0.28 W [measured, 1.1.9]. The new rule looks at the last pictures and takes the lowest row that finishes them in time, 572 MHz at the least. A picture that is suddenly heavier, work that goes on, and the first job after a pause get the highest clock at once, for 50 ms only. [Host] In the model a film in Safari goes from 853 to 281 mW without losing a picture, and calculations and short jobs are as fast as before; where a film suddenly turns into a heavy animation, the first picture or two are late.
- **The rest of a USB socket: why it did not halt.** On the way to state 2 macOS's driver switches off seven of eight event rings and leaves the controller running; it halts it only when the whole system sleeps (read in macOS 27.3's driver). Now we halt it and start it again. The switch `debug.surface_usb_rest` stays off.
- **The touch controller's rest in the dark comes on by itself once it has been tried.** Only a finger can show whether a tap on the dark display is still heard. With `debug.surface_touch_rest` at 1, two taps on the dark display that are heard are noted on the disk, and from then on it rests by itself after every start; if it ever goes wrong, it rests no more. Until it has been tried, nothing is different.
- The core is unchanged [host].
- **On the Surface** [measured]: on the charger, in the first 150 seconds or so, the disk rested lightly for 39.9 seconds and deeply for 31.9; films open as fast as without the rest (4 runs). How many watts it saves has not been measured. The health check found no crash.
- **The GPU's new rule on the Surface (`debug.surface_gpu_ease` from 0 to 100)** [measured]: with a film in Safari the clock went from 1350 to 572 MHz, the GPU from 813 to 418 mW and the whole machine from about 12.5 to 11.8 W, and no picture was lost. Dragging a window 1.73 → 1.51 W, scrolling 2.01 → 1.70 W, Mission Control 1.71 → 1.45 W (GPU), with as many late pictures as before. Very short calculations pay for it: a small job after a pause takes 0.95 instead of 0.61 ms, jobs that follow each other 1.5 to 2.0 instead of 0.61 ms, and lasting work is about 6 % slower. The user accepts a little less speed for less power in the balanced mode, so it is on from 1.1.12.
- **The video unit's firmware stopped once** [measured]: while the health check opened many films one after another, the firmware reported an exception of its own; both streams were lost and 10 pictures were bad, and the driver started it again about a second later. 13 more runs of the same check were clean. It is the only such case in the journals kept from 1.1.x, and the cause is not known.

## 27.3-1.1.9 (2027-01-02)

**The dark machine takes less: the panel and the Wi-Fi radio rest by themselves, which was measured to save about 1 W and 0.5 W. The USB sockets still cannot rest, and that stays off.**

- **The panel rests while the display is dark.** The switch of 1.1.7, `debug.surface_panel_rest`, is now set to 2 a minute after the start. Measured with 1.1.7: the dark machine goes from 5.85 to 4.88 W, and none of 45 rests failed [measured]. The first rest of every start is still a trial of 10 seconds, and a panel that does not come back rests no more. If an earlier start ended on one of the steps, this version does not switch it on by itself. Writing 0 switches it off until the next start. Nobody has yet looked with their own eyes whether picture and brightness come back as they were.
- **The Wi-Fi radio rests while the display is dark.** The switch of 1.1.8, `debug.surface_wifi_dark`, is now 1 from the start. Measured with 1.1.8, the panel awake: the dark machine goes from 6.00 to 5.49–5.51 W, give or take 0.1 W; a download is 4.5 % slower, within the 5 % settled before; the radio is awake 9 ms after the light at the latest [measured]. The price: whoever connects from another computer while the display is dark gets the first answer after a silence about 0.1 seconds later. With the display on nothing changes. Writing 0 switches it off until the next start.
- **The rest of a USB socket: one step further, not usable yet.** With 1.1.8 both controllers stayed at state 3. A driver has two wishes of its own for its power, the kernel takes the highest, and macOS's lower floor moves one of them at most [the first half measured, the second inferred]. Both now go down and up together. Measured with 1.1.9: the floor is accepted and both wishes go to 2, but the controller itself does not halt (reason 6), and the driver puts everything back. The switch `debug.surface_usb_rest` is still off after a start, and USB works as before.
- **The three clock rules of the last version, measured: none is on by itself** [measured, Surface, 1.1.8]. The GPU's rule does lower the clock, but the whole machine takes only 0.16 to 0.26 W less, while two runs without it are 0.21 W apart; the chip's own figure for the GPU is at most 0.12 W lower. The processors' rule was measured once for each value: the second group's clock did not come down and nothing was saved, and the measurement was ended early. A higher clock for the start of a program (`debug.surface_clock_start`) makes it 0.2 % faster, while two runs without it are 3.9 % apart: that stays off too.
- **Both together** [measured, Surface, 1.1.9]: dark, battery full, on the charger, the whole machine takes 4.57 to 4.98 W, 4.80 W on average of six; 1.1.8 took 5.92 to 6.07 W the same evening. Dark and lit again never failed, at 120 and at 90 Hz, and after an ordinary restart the panel's rest came on by itself.
- **The touch controller's rest in the dark** (`debug.surface_touch_rest`): 0.14 W less on average, while two looks at the same state are 0.04 to 0.32 W apart. That is no proof of a saving, and it stays off [measured].
- All 94 groups of host tests pass [host]. The core is unchanged, and by the user's word it did not go through the emulator again.

## 27.3-1.1.8 (2027-01-02)

**At most 90 Hz in the saving mode; the two rules that saved nothing in the last version are written anew; USB, touch and the Wi-Fi radio can rest while the display is dark. Apart from the 90 Hz and the way a decoded picture is waited for, everything new is off after every start.**

- **The saving mode has 90 Hz at most.** The panel has one more rate: 2602 lines a refresh, about 89.82 Hz (inferred from the time of a line, measured when it is used). When the saving mode begins, the rotation program asks the system for 90 Hz, and for the old rate when it ends; 60 Hz chosen in the system stays 60, and so does what is chosen by hand meanwhile. Before the first change a word is written to the disk, and the rate is measured after it; if it is not right the old one comes back and 90 Hz is not used again in that start. System Settings lists 90 Hz as well because of this.
- **The variable refresh works at 90 Hz too.** Its steps are 90, 45 and 30 Hz. At 90 Hz 60 pictures a second would be seen for 11 and 22 ms by turns; after half a second of that every refresh is one and a half steps long, so each picture stands for 16.7 ms, and about one in five seconds for 11 [host]. The switch is still `debug.surface_follow`.
- **The rule for the GPU's own lower clock is new.** It saved nothing because it gave every picture the time of one refresh, while the big pictures of the moving wallpaper really have up to 13 ms. Now it counts to the moment at which the picture should be seen. [Host] The model goes down to 820 MHz without losing a picture. The switch is `debug.surface_gpu_ease`.
- **The rule for the processors' lowest clock is new.** The second group stayed at 3436 MHz because short work of the wallpaper, 30 times a second, held the clock for 300 ms each time. Now the driver looks once more after a few milliseconds, and only what still works then gets the highest clock. So that programs do not start more slowly, the kernel tells the driver when one is started (core patch 0044, which acts only while the clock is lowered). The switches are `debug.surface_floor` and `debug.surface_floor_patience`; `debug.surface_clock_start` raises the clock for every program that starts.
- **A USB socket with nothing in it can rest.** With `debug.surface_usb_rest` at 1 the controller halts and the socket's PHYs are suspended; another processor tells us when something is plugged in, without waking the controller. At 2, while both controllers rest, a supply shared by the chip can go one step down, provided that the clocks are read to be at the crystal. The steps follow Guoguang's patch 0059.
- **The touch controller can rest while the display is dark.** With `debug.surface_touch_rest` at 1 it is told to sleep 2 seconds after the display went dark and woken when it is lit; touch is back about 60 ms later. If it does not wake it is started anew. Whether a tap still lights a dark display depends on the controller reporting it by itself, which is not known.
- **The Wi-Fi radio can rest while the display is dark.** With `debug.surface_wifi_dark` at 1 it sleeps after 10 seconds of darkness with fewer than 20 packets a second, and wakes for more traffic or as soon as the display is lit.
- **Decoding a film wakes the processors far less often.** The driver used to look every 50 microseconds whether a picture was ready, which woke a processor about 2030 times a second for the moving wallpaper [measured, 1.1.6]. Now it goes by the times of the last 16 pictures and looks only when one is nearly due. [Host] 217 looks a second; a program that decodes one picture at a time is 3 % slower. There is no switch.
- **Two modes had wrong names in the tool that reads the power chips.** 4 is the low mode, 3 the lowest.
- Only core patch 0044 touches what is needed to start, so this version started in the emulator first.
- The core was compared with the last version's function by function: of about 28,000, the one that starts programs has 6 instructions more, and there is the patch's new function; 11 others keep their number of instructions, all in the two files that the patch changes [host]. All 94 groups of host tests pass [host].
- **On the Surface** [measured, 2027-01-02]: the health check passes, there is no crash record, the version is confirmed. The panel runs at 89.82 Hz at the new rate; the saving mode brings 90 Hz and Balanced brings 120 Hz back. With the display lit and the lock screen's wallpaper moving, the whole machine takes about 13.5 to 14.0 W in Balanced and 9.5 W in the saving mode (measured once each, with the mode's other limits); 90 Hz alone takes 13.1 W, which is within the error.
- The touch controller rests and wakes, in 64 ms [measured]; the radio's rest can be switched on and taken back [measured].
- **The rest of a USB socket does not work in this version**: both sockets failed the driver's own check and were put back by themselves, and the sockets are as before [measured]. The shared supply was therefore not tried.
- Not known: whether the change to 90 Hz can be seen as a flash; whether the two new rules for the GPU and the processors save power on the machine; whether a tap lights the display while touch rests.

## 27.3-1.1.7 (2027-01-02)

**Preparations for using less power: a lower GPU clock for light pictures, a panel that really rests while the display is dark, and a refresh rate that follows what is shown, all behind switches for now.**

- **With a film or a moving wallpaper the GPU can lower its clock by itself.** Until now it ran at its highest, 1350 MHz, as soon as it was busy for 15 % of the time. The new rule looks at the neediest picture of the last 6 to 8 seconds and how much time it had left before the moment at which it should be seen: while pictures come steadily and no program uses the GPU, the clock goes down step by step; a picture that is nearly late, or a program's job, brings the highest back at once. The switch is `debug.surface_gpu_ease`; it is off after every start and does nothing in the performance mode.
- **While the display is dark the panel itself can rest.** Until now dark was only the brightness 0: the panel, its link and the picture went on. With `debug.surface_panel_rest` at 1 the panel sleeps, with 2 the link and the picture stop as well. Its supply stays on. The first time in a start that a level is used, it sleeps for only 10 seconds, wakes by itself and checks that the picture arrives; only then does it rest for longer. If it does not, the link is set up again and the panel rests no more in that start. The switch is off after every start. The steps follow Guoguang's patch 0059 for the Yoga (BSD-2-Clause-Patent, `exp/el2-v5`), with the X2's register addresses.
- **The processors' lowest clock with a lit display can be lowered.** While pictures are shown the second group of cores never goes below 3436 MHz, only because the firmware starts it there. `debug.surface_floor` takes 1000 to 4000 (MHz); 0 is what there was, and is what every start has. It counts only in the balanced mode while the disk rests, and a program that works for more than 3 ms without a pause gets the same clock as before.
- **The outputs of the power chips can be looked at.** `sudo sysctl debug.surface_rails=look` reads the power chips once; it only reads and switches nothing. `diagnostics/rails.py` puts names to the result. Names and modes are inferred from older chips.
- **The refresh rate can follow what is shown, from 30 to 120 Hz.** Until now it went down to 30 Hz only when the picture stood still. When this is switched on, the panel leaves out the refreshes that would show the same picture once more: 60 pictures a second give 60 Hz, 30 give 30 Hz, and a film with 24 gives 48 Hz; while something scrolls or the mouse moves, two new pictures in a row bring back 120 Hz. The system's beat stays the same, and a picture appears when it would at a fixed 120 Hz. The switch is `debug.surface_follow`, off after every start. The first time it is switched on in a start it checks itself for about 0.7 seconds, and if anything is not as it should be it is not used in that start. A word is written to the disk before that check; if the machine does not come back from the check or from the first minute of use, this version leaves it alone from then on, until `/private/var/log/surface-follow-27.3-1.1.7.txt` is removed.
- [Host] The variable refresh was compared picture by picture with a fixed rate, 19011 pictures in random mixtures: 5 came half a step later (about 4 ms), none more; ninety minutes with about 190,000 pictures were simulated as well. A review found eight more faults, all repaired before the first use; the most important one made the refresh slow down for a moment while something scrolled.
- **About 67 MB less is written after a start.** Programs have the NPU service translate their networks anew at every start, and it used to write each result in full even when nothing had changed. Now the result is compared with the file on the disk and only what differs is written. Tested on the [host]; how much less the Surface writes has not been measured yet.
- **Four repairs to the panel's rest before its first use.** A review found four cases on the model in which the picture would not come back or the machine would restart: the panel forgets how its light is set and refuses one write; both going to sleep and the way back fail; a clock of the display link stops halfway; the time that waking takes counted as part of the trial. All are repaired and are now part of the tests.
- [Host] 90 groups of tests pass.
- [Measured] Checked 161 seconds after the trial start: the film's pictures are the same, Live Text is correct, all 41 kinds of drivers are there, memory is complete, no crash, confirmed.
- [Measured] The panel's rest works: dark and lit again twice at each level, without a failure. Waking takes 44 to 63 ms at level 1 and 16 to 22 ms at level 2.
- [Measured] Dark and fully charged, the whole machine takes 5.85 W; with the panel's rest at level 1 it takes 5.47 W, at level 2 4.88 W, about 1 W less. Measured in turns; the two runs at level 2 differ by 0.04 W. The slowest waking took 63 ms, and none failed.
- [Measured] The variable refresh passed its own check, and switching it off works too. On the lock screen with its moving wallpaper it saves nothing: 13.50 W without and 13.52 W with it, four times each. That wallpaper has about 100 pictures a second, so the driver stayed at 120 Hz all the time and there was no refresh to leave out. What it saves with films of 24 or 30 pictures a second is not measured yet, and nobody has judged the picture by eye.
- [Measured] On the lock screen with its moving wallpaper the GPU's own lowering saved nothing: at most 22 of 2400 pictures were drawn at a lower clock, all others at 1350 MHz, and at 115 % there were 48 that took more than one refresh. The rule asks for about 1130 MHz, yet with the GPU held to 760 MHz by hand this wallpaper loses no picture, so the rule is too strict; it is being changed.
- [Measured] Lowest clocks of 3000, 2400 and 1800 MHz for the processors saved 72, 120 and 127 mW, while two runs with the same setting already differ by 61 mW: no real gain. Only the first group of cores went down (3072 to 1939 MHz); the second stayed at 3436 MHz, and the reason is being looked for. Pictures, calculations and opening programs did not become slower.
- [Measured] The power chips were read once with `look`, and the machine went on as before.
- [Measured] Level 2 of the panel's rest was tried fifty more times in a row, dark for 0.3 to 30 seconds each, and once for 8 minutes at the end. The driver rested 44 times (a few dark spells were too short to fall asleep), none failed, the slowest waking took 22 ms, and the machine did not restart. That the display was lit is the driver's own judgement; nobody has looked at it yet.
- [Measured] 200 seconds after a start the NPU service has written less than 2.1 MB, against 67 MB with 1.1.6; the whole machine about 957 MB, against about 1008 MB. Each version was measured once.

## 27.3-1.1.6 (2027-01-02)

**The GPU's completion interrupt is no longer given up by mistake, programs no longer hang after the video unit has failed, and the Wi-Fi card really hears that it may rest.**

- **Repaired: the GPU's completion interrupt could be taken for useless.** In the moment of a change of rings the driver counted one job too few. If nobody used the machine at the first start of a new version, it believed that more than a hundred jobs had ended without an interrupt, and that version looked by itself all the time from then on. Now the count only goes up, and one less is not taken for billions. All earlier versions have the mistake; 1.1.5 met it at its first start. If it really is given up, the next start tries once more, and only a second failure is final.
- **A program that plays a film no longer waits for ever after the video unit has failed.** While 1.1.5 was tested, several films were opened one after another and the unit reported an error. It recovered by itself after about 9 seconds, but the program went on waiting for the pictures that were under way. Our service had only answered "failed", and VideoToolbox does not hand the pictures back for that. Now every picture that failed or was refused goes back to its program, exactly once. A film that is opened right after a failure waits for at most about 0.6 s, where it was refused before. The firmware's own reason is written into the journal; why the error happens at all is not known yet.
- **The command to rest now reaches the Wi-Fi card's radio.** Until now `debug.surface_wifi_rest` did nothing, because the command ended inside the driver. The switch is off after every start, and stays so until it has been measured.
- **The entry for 0.9.31 is corrected.** It said that the radio sleeps between packets on the battery. It never did.
- **The graphics driver notes very long work in the system's log.** Only work that had the GPU for 20 milliseconds or more, and at most 8 lines for each program; it is to show what is drawn when the picture stands still for a moment about 6 seconds after a start. How things are drawn has not changed. The driver has a new number, `27_3_1_1_6`; at the first start shaders may have to be compiled again, which makes that start a little slower (inferred).
- **When a motion sensor reports an error, the journal also keeps the error's number and who sent it.** Two or three minutes after a start there are five refusals, at a time when we had asked for nothing; the reason is not known yet.
- [Measured] 240 pictures all correct and none late, Live Text correct, `films same`, all 41 kinds of drivers there, memory complete, no crash, confirmed.
- [Measured] This first start also stood at the lock screen with hardly any work for the GPU, the same situation in which 1.1.5 gave the interrupt up. This time it was kept: 18 jobs ended and all 18 were heard of. It takes over for good after 200 jobs, which had not been reached when this was written.
- [Measured] The new log lines show what is drawn about 6 seconds after the start: two heavy pictures of WindowServer, with 38 and 28 render passes, which took the GPU 65 and 54 ms. Why they are so heavy is not known.
- [Measured, 1.1.5] The lock screen with its moving wallpaper takes 13.5 W for the whole machine at 99.7 pictures a second. With the GPU held to at most 915, 760 and 572 MHz it takes 0.7, 1.3 and 1.6 W less; the first two keep the number of pictures, 572 MHz falls to 78. The saving mode saves 3.5 W altogether, 45 % of it by the GPU and 55 % by the processors.
- [Measured, 1.1.5] Preferring the slower group of cores saves 0.9 W, but small programs start 52 % slower and calculations take 18 % longer, so it stays as it is.
- [Host] 86 groups of tests pass. The new video test makes the old service wait for 6 pictures without end, and passes with the new one.
- [Measured] Beside a film that was playing, 1330 more were opened in 200 seconds: none failed, every picture was handed back, and the longest wait was 24 ms.
- [Measured] Dark and fully charged, the whole machine takes 5.6 W, the chip 0.9 W of it. Two things already in use save 2.1 W (the disk's link rests) and 0.45 W (the Wi-Fi card's link rests).
- [Measured] Letting the Wi-Fi radio rest saves another 0.34 W (5.61 to 5.27 W). The price: a ping takes 19.6 ms instead of 9.6, and the first data after a pause arrives about 120 ms late. The switch stays off.
- Not known: whether every program goes on when the video unit really fails again; it did not happen in those 1330. Why the firmware reports this error (`0x5000003`).

## 27.3-1.1.5 (2027-01-02)

**A restart in order is no longer taken for a crash, and the disk is written less at rest.**

- **Repaired: a mistake that could leave the processors slow for good.** At the first start of a new version the driver writes a word to the disk before it raises the clock of the second group of cores (up to 4.03 GHz), and turns it into "works" after a minute. If the machine was restarted in order within that minute, every later start believed that the last one had crashed, and that version never governed the second group again. Now the word also becomes "works" when the system goes down in order, once the clocks have been checked. After a real crash the word stays as before. The same version then tries once more, and gives up for good only if it stops at the same step again.
- **This happened in 1.1.4.** From its second start on, the second group did not follow our clock rule, and heavy work was slower. Figures of processors and power that were measured in 1.1.4 after that cannot be compared with other versions. A machine that had run for a minute before its first restart was not affected.
- **The internal disk had the same mistake, repaired as well.** It only mattered when macOS was started from another disk and restarted within 20 seconds.
- **The drivers' journal writes far less once its first file is full.** States that were repeated every few seconds are written only when they change, and otherwise every five minutes at most. Each later file should hold about 5 hours (an estimate), before it was about 17 minutes. The first file is exactly as before.
- **The neural engine service gives each network a space of its own.** Before, all networks shared one, and some left something in it that kept others from being loaded.
- **The internal interface that AirDrop uses no longer counts as a second Wi-Fi.** The list of network ports had two of them, a real Mac has one. By the source AirDrop is not affected; nobody has tried it yet.
- **Pictures can be scaled to the whole panel; off for now.** This is for "Larger Text" and "More Space" in System Settings. The GPU does it while it copies the picture. How sharp it is and where the pointer stands has to be looked at on the machine first. How much of the panel a smaller picture takes is the system's word: if it wants all of it the picture is scaled, otherwise it stands in the middle as before.
- **Two power switches are gone: `debug.surface_calm` of 1.1.4 and `debug.surface_gpu_desk` of 1.1.0.** Both were off anyway. Measured on the machine, neither saved power. With a moving wallpaper `gpu_desk` was at work all the time, but one job longer than about 3.2 ms within three seconds kept it at the highest clock, and there always was one. A new rule that goes by the time of the whole picture is being written. The control center's low power mode is not affected.
- [Measured] The case that went wrong in 1.1.4, tried on purpose: 7 seconds into the first start the processors' note still said "being tried", and the machine was restarted in order at once. At the next start the note said "works", and both groups of cores were governed.
- [Measured] At the first trial start the GPU's completion interrupt was taken for useless and given up by mistake. The driver then looks by itself all the time; pictures are not affected. The cause is that the driver counted one job too few while it changed rings, not a dead interrupt, and earlier versions have it too. With the note removed the interrupt worked at the next start and at the two after it. To be repaired in the next version.
- [Measured] Once, while films were opened half a second apart, the video unit reported an error. It came back by itself after about 9 seconds, but the test program went on waiting and had to be ended. The same test was fine in a later start. Nothing of the video part changed in this version; the cause is being looked for.
- [Measured] The list of network ports has one Wi-Fi only. AirDrop's interface is running.
- [Measured] 240 pictures all correct and none late, Live Text correct, all 41 kinds of drivers there, memory complete, no crash, confirmed.
- Not known: how long the later journal files really last, none has been filled yet. AirDrop has not been tried with another device. Scaled pictures have not been looked at on the machine. The internal disk's case has not been reproduced on the machine.
- [Host] 85 groups of tests pass.

## 27.3-1.1.4 (2027-01-02)

**Networks with several shapes are calculated in the one the program asks for, and the drivers' journal goes on until the machine is shut down.**

- **Repaired in the neural engine's service: of a network with several shapes the first was always taken.** A program that asked for another got a wrong result or none, which is why the analysis of films in Photos failed. Now it is the shape that the program asks for.
- **The neural engine's service no longer fills the system's log with errors.** For a picture of another program it first tried a way that is always refused, each time anew: more than fifteen thousand errors in one start. Now it remembers a refusal and takes the right way at once. It also leaves no more empty folders, and those that are there go after a day.
- **Bluetooth is ready sooner after a start.** The system's Bluetooth program begins before our service and has to be called once more. That was after a fixed 3 seconds; now it is as soon as it is known to have missed us.
- **Three more of the system's services are looked after when the machine shuts down.** milod, mlhostd and akd often have nothing to do then, and were still waited for for the full 5 seconds. Idle ones are now ended after 1.5 seconds; those at work are waited for as before. Only shutdowns that these services held up become shorter.
- **Repaired: the cleaning program of 1.1.3.** It judged old files by their dates, and a start that is not told the time writes 2 December 2026, so quite new journals could be taken for old ones and deleted. Now it goes by the order in which the files were made on the disk, and the latest 60 always stay.
- **The drivers' journal no longer stops when its file is full.** The first file keeps what was written at the start; what comes later goes to two files that take turns. For now they hold about the last half hour; the next version will make that longer.
- **A picture smaller than the screen is shown in its middle, with black around it.** System Settings offers 1434 × 896. Choosing it would have stopped the desktop, also after a restart (seen in the code; nobody has met it).
- **A switch to save power is prepared, and off.** While only light work is shown on the screen, the processors take a lower clock. What it saves, and whether it stays as smooth, has to be measured on the machine before it is decided.
- **A new diagnostic tool: for how much of the time the links to the disk and to the Wi-Fi card rest.** It only reads counters and is off by default.
- [measured] The drivers' journal: the first file was full about 15 minutes after the start, the other two after 32 and 50; then it went back to the earlier of them, and was seen to grow there for two more minutes.
- [measured] The system's Bluetooth program is called again 3.4 and 3.5 seconds after our service begins to listen; before it was 4.4.
- [measured] The links to the disk and to the Wi-Fi card rest for 98 to 99 % of the time (soon after a start, nobody at the machine, two looks each). The deeper level of rest is enabled; whether it is reached this tool cannot tell.
- [measured] The cleaning program was rehearsed first: 0 files to delete. 240 pictures all right, Live Text right, all 41 kinds of drivers there, memory complete, no crash, confirmed, and two more restarts without trouble.
- [measured] Errors in the system's log about refused pictures of other programs: 51 in almost an hour, where one start had 15,490 before (the two did not last equally long). The analysis of films in Photos did not report a missing result either, but whether it looked at a film in that time was not checked.
- [measured] A shutdown after an hour took 1.6 seconds from beginning to end: milod and akd were both ended early, and nothing else held it up. Two restarts about a minute after a start were not faster: there it was software update and other services of the system, and the full 5 seconds passed.
- [measured] The switch to save power had no effect this time: on the lit lock screen the clocks of the processors and the GPU were the same with and without it, the whole machine took about 12.4 watts either way, and pictures and the start of programs were the same too. It stays off; the reason is being looked for.
- Not known: wrong results were measured for one network only (the saliency network at 224 × 168); for some dozens of others they are inferred. 1434 × 896 has not been chosen on the machine yet. Seven networks still cannot be used: Apple ships them only as finished programs for its own neural engine.
- [host] 83 groups of tests pass.

## 27.3-1.1.3 (2027-01-02)

**The neural engine's service takes only 8.6 MB of memory at rest, old journals and caches clean themselves up, and the colour filters of Accessibility are connected.**

- **The neural engine's service takes hardly any memory at rest.** It keeps the networks it has translated, and each of them had a second copy of its weights in memory. Now the saved file on the disk is used in its place, and the system can take that memory back at any time.
- **Networks that nobody uses leave the disk.** Until now no translated network was ever deleted. Now one goes after 30 days without use, and above 2 GiB the one that has been unused for longest. At most one goes in an hour, never one in use, and a network that is needed again is translated again by itself.
- **The drivers' old journals are cleaned up once a day.** Those of the last 60 starts stay, and everything younger than 30 days.
- **The colour filters of Accessibility are connected.** Turning them on in System Settings did nothing before. An external display has none, as for Night Shift.
- **After 49.7 days without a restart, the neural engine's regular reports no longer stop.** That was the reports alone, not the calculations.
- [Measured] After the neural engine had read 220 pictures in a row and then rested for 4 minutes, the service's memory fell from 406 MB to 8.6 MB; before this version it was 307 MB at rest. The 15 networks that it keeps have 299 MB of weights, all from the files. A picture still takes about 0.3 s, every result was right, and the test program did not grow.
- [Measured] The first clean-up deleted about 40 old files, all from versions 0.0 and 0.1. It had been rehearsed before, listing the files without deleting any.
- [Measured] After a restart a user can turn on the energy counters without an administrator. That had not been tried in 1.1.2.
- [Measured] The system no longer reports at its start that it cannot set the colour matrix. 240 pictures all right, all 41 kinds of drivers, memory complete, no crash, confirmed.
- [Measured] In addition to 1.1.2: its 5.4 W at rest are with the display dark. With the lock screen lit all the time the whole machine takes about 13 W, and the saver mode 3.6 W less (measured on 1.1.2). What takes it is being looked into.
- [Measured] In addition to 1.1.2: of the 17 pictures of a 4K film at 60 a second that took longer to decode than one picture's time, 11 are the key pictures, one a second, of about 23 ms each.
- Not known: nobody has looked at a colour filter on the panel yet. The cache of networks has not reached a point where something has to go, so none has been deleted on the Surface.
- [Host] 81 tests passed.

## 27.3-1.1.2 (2027-01-02)

**The control center can read the power without an administrator's password, and what the three modes take is measured.**

- **The energy counters no longer need an administrator each time.** Once an administrator has turned them on successfully, every user may turn them on, so the control center can show the power of the whole machine. Turning them off is still the administrator's, and they are still off at the start.
- **A calculation that fails on the neural engine is reported to the program.** A failed one had no notice of its end, and the program could wait for ever. Now the notice always comes, and only once.
- **Two kinds of "late ends" in the GPU's journal were booked wrongly.** The jobs were done in time, and only the record was behind. It is right now. The GPU works as before.
- [Measured] **`sys` is the power of the whole machine without what charges the battery, and `usb1` is the input at the charging port.** With a full battery and no current in or out of it, `sys` is 5.37–5.55 W and `usb1` 5.21–5.40 W at rest. With all processors busy `sys` is 21.8–22.8 W, and `usb1` is 0.55–0.83 W lower. In 1.1.1 `usb1` was above `sys` because the battery was still charging.
- [Measured] The whole machine in the three modes, measured on 1.1.1 with the charger connected and the screen locked, in watts:

  | State | Balanced | Saver | Performance |
  | --- | --- | --- | --- |
  | At rest | 5.4 | 5.3 | 5.7 |
  | All processors | 22.1 | 11.6 | 22.0 |
  | GPU | 13.5 | 6.5 | 13.8 |

- [Measured] The GPU has at most 572 MHz in the saver mode and takes 2.35 times as long for the same work. Above the power at rest, a piece of work takes about a third of the energy of the balanced mode. With the power at rest included it takes about 13 % more.
- [Measured] While the video unit decodes 4K at 60 pictures a second, the whole machine takes about 0.7 W more than without a film (balanced), and the saver mode takes 0.3–0.45 W less than the balanced one. At 1080p the difference is smaller than the drift of the measurement. There was no window, so the part that draws to the screen is not measured.
- [Measured] Before an administrator had turned the counters on, a user was refused. After that a user can turn them on and not off. The neural engine read 220 pictures in a row without growing, and with no error in the log. 240 pictures all right, memory complete, no crash, confirmed.
- Not known: `sys` has not been compared with the battery's figures with the charger unplugged. Turning the counters on after a restart without an administrator has not been tried. The notice of a failed calculation was tried on a Mac alone; none has failed on the Surface.
- [Host] 79 tests passed.

## 27.3-1.1.1 (2027-01-02)

**Power can be read while the charger is connected, and the largest GPU buffer can really be had.**

- **The chip's own energy counters can be read: `debug.surface_power`.** Off after every start, turned on by an administrator, and only read, never written. It shows the milliwatts of `sys` (the whole machine), the chip, the memory, the two groups of processor cores, the GPU and others. The addresses come from Qualcomm's public patches for Linux.
- **A program can have the largest GPU buffer that the system promises.** The system named about 4 GiB, and refused it when a program asked. Now both agree: 4 GiB less 16 KB.
- [Measured] Buffers of 1, 3 and 4 GiB: 323 reads, writes and copies all right, in both ways of asking.
- [Measured] The first reads of the counters did not restart the machine. With the charger connected and the screen locked, 30 s each, in milliwatts:

  | State | `sys` | Chip | GPU | Memory |
  | --- | --- | --- | --- | --- |
  | At rest | 9403 | 2545 | 533 | 281 |
  | All processors | 24737 | 17096 | 407 | 335 |
  | GPU | 14356 | 5964 | 4110 | 214 |
  | At rest again | 6821 | 1091 | 122 | 122 |

- [Measured] 240 pictures all right, memory complete, no crash, confirmed.
- Not known: whether `sys` is the true power of the whole machine; it has not been compared with the battery's figures with the charger unplugged. `usb1` shows 17090 mW, more than `sys`; what it means is unclear. (What the two mean was measured later, see 1.1.2.)
- [Host] 79 tests passed.

## 27.3-1.1.0 (2027-01-02)

**A notice of touches for the on-screen keyboard, and how much network each program uses.**

- **A program can be told that a finger has just touched the screen.** The touch driver has a number, `SurfaceTaps`, that goes up by one for each finger put down. The on-screen keyboard of the control center uses it to know that a text field was tapped. It is a count alone, without places, and it is not in the journal.
- **The system can count the TCP traffic of each program.** macOS 27.3 wants at least 848 bytes of details about a connection, and the published source makes 832, so every one was thrown away. The 16 bytes are there now, at the place where they were measured on a Mac.
- **A GPU clock for the desktop's own work, for now behind a switch: `debug.surface_gpu_desk`.** While no program uses the GPU, the clock follows the time that the desktop really needs for a picture, which can save power. It is off at every start. Whether it will be on by itself is decided once the smoothness has been measured with the screen unlocked.
- [Measured] The details of a TCP connection went from 832 to 848 bytes, and an update has 512, both as on a Mac. `nettop` lists 25 programs, 18 of them with traffic.
- [Measured] `SurfaceTaps` is there and is 0 after the start. Nobody has tried it with a finger yet.
- [Measured] 240 pictures all right, memory complete, no crash. GPU memory, tested on 1.0.21: buffers of 1 GiB and 3 GiB, 158 checks of reads, writes and copies all right, and the memory is back 12–46 ms after use.
- Not known: how much power the switch for the desktop's GPU clock saves and whether it costs smoothness. Neither was measured. The screen was locked during this test, so there are no figures for dragging a window either.
- [Host] 78 tests pass. [Emulator] The restart and the page tests pass.

## 27.3-1.0.21 (2027-01-02)

**Three performance modes, and a picture that moves a little against burn-in. Both are as before after a start and change something only when chosen.**

- **`debug.surface_mode`: 0 balanced, 1 saver, 2 performance.** Every user may write it, and a restart brings balanced back. The Surface control center uses it.
  - **Balanced** is what there was. The old and the new rule for the processors gave the same answers in 20 million random looks.
  - **Saver**: only processors 0–5 are given work, at 2918 MHz at most; the other six rest but are not switched off. The GPU goes up to 572 MHz.
  - **Performance**: processors and GPU go up sooner and come down later, and the fan gets its strongest profile. The highest clocks and the limits for temperature and power stay. It counts only on external power; without it the machine is balanced at once.
- **`debug.surface_shift`: 1 turns the moving picture on.** The whole picture takes another place every three minutes, at most 3 pixels away, 49 places in all.
- Switching the idle GPU off (IFPC) is not there yet: a mistake could leave the machine standing still, so it waits until somebody is beside it.
- [Measured] Twelve threads at full load for a minute, one round each:

  | | Balanced | Saver | Performance |
  | --- | ---: | ---: | ---: |
  | Work done per second (points) | 7316 | 2876 | 7321 |
  | Temperature after the minute | 73.3 °C | 50.0 °C | 74.4 °C |
  | Fan after the minute (turns a minute) | 4541 | 3401 | 4773 |
  | One thread (points) | 672 | 486 | 672 |
  | First small job after a pause | 1.30 ms | 1.80 ms | 0.99 ms |

- [Measured] The performance mode does not raise the score at full load, as the highest clocks are the same. It answers sooner: 0.3 ms less after a pause.
- [Measured] In the saver, processors 6–11 were 0 % busy and stayed at 355 MHz. Going in takes 3–9 ms, going back to balanced 1–6 ms.
- [Measured] Two sleeps in the saver, each with a clean wake. The machine was still in the saver afterwards, and the other six processors were back at their lowest level.
- [Measured] 240 pictures all right, memory complete, no crash.
- Not known:
  - How many watts the saver saves. The power of the whole machine cannot be read on the charger yet.
  - What the modes and the moving picture do to dragging a window. The screen was locked during the test and gave only 98–102 pictures a second. The three modes did not differ, but this is no valid figure.
  - How the edges of the screen look while the picture moves. That needs somebody's eyes.

## 27.3-1.0.20 (2027-01-02)

**Two useless things are no longer done when a program starts.**

- **A block of memory is not compared with itself byte by byte any more.** For each part of the system's libraries the kernel looks for the pager that belongs to it whenever a program starts. It used to compare two descriptions from beginning to end, and they are nearly always the very same one. Now the addresses are compared first.
- **Debugging words are read once, when the kernel starts.** Four places left over from bringing the port up searched the whole start line each time a program started or ended, a file system was asked for or a mapping failed.
- Only six functions of the kernel have other instructions, and all of them are for starting, ending and mapping programs.
- **After a sleep the processors' share of the system cache is looked at,** and turned on again if it is off; the journal has a line `cpucachewake`.
- [Measured] `/usr/bin/true` from its start to its end: 936 → 898 µs (one round, 400 times). An M4 Mac takes 701–739 µs.
- [Measured] Dragging a window twice: 119.6 and 119.7 pictures a second, no worse. 240 pictures all right, memory complete, no crash.
- [Measured] Three sleeps in a row, each with a clean wake and the network back after 1–2 s. The processors' share of the cache was still on after each of them (`why=0 state=1 lost=0`), so it did not have to be turned on again.
- Not known: whether a longer sleep loses the share. It would be turned on again by itself, but that path has not run on the machine yet.
- [Host] 75 tests pass. [Emulator] Start, restart and the tests of memory pages pass.

## 27.3-1.0.19 (2027-01-02)

**The processors' own share of the system cache is on from the start.** Working on 12 to 40 MB of data, they wait 20% to 50% less for memory.

- **It was never on:** the chip has a cache that everybody shares, and Linux gives the processors 7.5 MB of it at its start. The firmware leaves that share off; 27.3-1.0.12 was the first to see that its size was 0.

| [Measured] One read at a random place in so much data (27.3-1.0.18, one start) | Off | On, two rounds |
| --- | ---: | ---: |
| One core, 12 MB | 20 ns | **12 and 13 ns** |
| One core, 16 MB | 35 ns | **17 and 19 ns** |
| One core, 24 MB | 91 ns | **45 and 50 ns** |
| One core, 32 MB | 103 ns | **63 and 79 ns** |
| One core, 128 MB | 157 ns | 149 and 156 ns |
| 12 cores, 42 MB | 31 ns | **20 and 20 ns** |
| 12 cores, 72 MB | 88 ns | **74 and 75 ns** |

- Less data is in the 12 MB that each group of cores has for itself, and much more does not fit, so neither changes much. Reading and writing in order are as fast as before.
- **A word goes to the disk before it is turned on.** Should the machine stop there, the next start of the same version leaves it out. The start argument `surface_cpu_cache=0` leaves it off.
- [Measured] After the start its size reads 7.5 MB and its state is on. A dragged window averages 119.5 and 119.7 frames a second, the slowest 1% are 89 and 108, the first within a minute of the start. The memory that can be used is the same, and all 42 kinds of drivers are there.
- [Measured] Geekbench 7, the better of two runs each: **2715** single-core, **16271** multi-core and 22202 in Metal. They were 2709, 16267 and 22281 before, so the benchmark hardly uses this cache.
- **Not tried yet:** sleeping and waking with it on. Linux does not touch these settings before or after sleep.
- [Host] 74 tests pass.

## 27.3-1.0.18 (2027-01-02)

**This version is mainly for measuring; in daily use nothing is different.** What it costs to hand a job to the GPU can now be seen step by step, and the GPU's highest clock can be limited for a while.

- **The counters can be turned on:** `sudo sysctl debug.surface_gpu_price=1` begins, `=0` stops, and reading it gives the result; it is off otherwise. Before, whatever was written to it was refused. Two counts are new: reading a ring's number, and deciding whose turn it is.

| [Measured] 200 small jobs in a row, each time | 27.3-1.0.15 | 27.3-1.0.18 |
| --- | ---: | ---: |
| Looking at the rings after a job's words: waiting for the lock / holding it | 1.2 / 4.8 µs | **0.5 / 2.4 µs** |
| Looking at the rings in the interrupt: waiting / holding | 2.7 / 5.4 µs | **0.6 / 0.9 µs** |
| A submission's wait for the device's lock | 4.4 µs | **0.2 µs** |
| The whole interrupt handler | 11.7 µs | **5.0 µs** |

- This is why small jobs became faster in 27.3-1.0.17. Each takes 9.8 µs now, as in the version before.
- **The GPU's highest clock can be limited:** `debug.surface_gpu_most`, steps 1 to 9; 9 is no limit, and a restart brings it back.

| [Measured] Highest clock while a window is dragged | Average | Slowest 1% | How busy the GPU is |
| --- | ---: | ---: | ---: |
| 1350 MHz (no limit) | 119.7 FPS | 114 FPS | 18% |
| 760 MHz | 119.7 FPS | 108 and 114 FPS | 29% and 31% |
| 572 MHz | 119.7 FPS | 108 FPS | 36% |

- So dragging a window does not need the highest clock. How much power a lower one saves is not known: the machine ran from the battery only in the first minute after the start and from the charger afterwards, where it cannot be measured. Until it is known, the rule stays.
- `smallwork` refuses a word that it does not know; it used to run an empty loop and give a figure without meaning.
- [Host] 74 tests pass.

## 27.3-1.0.17 (2027-01-02)

**Pages of memory are 16 KB now instead of 4, as on a Mac: programs start 10% to 13% sooner. Small jobs handed to the GPU in a row take 9 to 13 µs each instead of 41.**

| [Measured] About 5 minutes after the start, the middle of three | 4 KB (27.3-1.0.15) | 16 KB (27.3-1.0.16) |
| --- | ---: | ---: |
| First use of 16 KB of new memory, and giving it back | 2.47 µs | **0.82 µs** |
| Starting `zsh` | 2.58 ms | **2.25 ms** |
| Starting `perl` | 8.93 ms | **7.94 ms** |
| Starting `osascript` | 31.3 ms | **28.2 ms** |
| From the kernel's start to the first picture | 2.68 and 2.69 s | **2.61 s** |
| System call, `stat`, pipe | the same | the same |
| Internal disk, 4 programs reading / writing in order | 6.9 / 5.6 GB/s (an earlier version) | 7.0 / 5.6 GB/s |

- **Once open, programs should run as fast as before** [inferred]. The processor's own tables still have one entry for each 4 KB; what changed is how much the system prepares and keeps account of at a time.
- **Memory:** the kernel itself needs about 270 to 300 MB less, for it has a quarter of the pages to keep account of. Each program takes a little more, `osascript` 26.4 MB instead of 20.8. Apple counts in pages how much background programs may hold before they are compressed: 195 MB with 4 KB and 655 MB with 16 KB, as on a Mac.
- **Making a thread has become a little slower:** mostly about 12 µs, where it was 11 to 12, most likely because each new thread has two pages of stack to clear, and a page is larger now [inferred]; on average it is only about 0.4 µs. The quickest run is still 10.7 µs.
- Small reads from the disk by one program are as before: 91 to 92 MB/s in three runs, 93 with 27.3-0.10.15.
- **The way back to 4 KB** is 27.3-1.0.15. Changing the argument by hand in the start menu does not work, because the boot loader refuses a changed line.

| [Measured] 200 very small GPU jobs in a row | 27.3-1.0.15 | 27.3-1.0.17 |
| --- | ---: | ---: |
| Handed in one after another, each | 41.3 µs | **8.5 to 13.2 µs** |
| Each waited for before the next | 43.1 µs | **16 to 36 µs** |

- Both rows were measured in two rounds. The first, just after the start, gave 8.5 to 9.2 and 35 to 36 µs, the second, 13 minutes after the start, 10.3 to 13.2 and 16 to 17 µs. Why they differ so much is not known. The same program takes 13 µs and 86 to 135 µs on an M4 Pro.

- **Why handing in was slow:** for each job the GPU's rings were looked at 4.3 times on average, each time with a lock held for about 5 µs, of which the hardware took 1.4. Most of the rest was reading how far each ring has come, from a page that the processor cannot cache, twelve times for each look. Empty rings are not read any more, a submission looks once less, and a change of program does not wait for the lock. The pages of 16 KB changed at the same time; which part each has was not measured.
- **No slow pictures any more when a program has just opened.** Drawing in tiles needs a piece of memory that used to begin small and was doubled again and again while the first pictures waited. Now its size follows from the number of triangles. [Measured] The longest picture in the first half second takes 6.8 ms instead of 11.3, and none is over 8.33 ms where two were.
- **The GPU's private memory reaches the system cache, too.** [Measured] With 256 bytes in a row per thread, reads go from 51.9 to 67.6 GB/s and writes from 22.0 to 38.8. Of 135 kinds of drawing 37 are 2% to 8% faster, and none is more than 2% slower.
- [Measured] Geekbench 7, the better of two runs each: **22281** in Metal (22276 in the other run, 21596 at best before), **2709** single-core and **16267** multi-core.
- At the start the internal disk's driver opens 4 windows onto the firmware's tables instead of 2048.
- [Measured] Of the 372 tests of upstream's conformance program only the known one failed; 86 groups of random kernels and 3000 comparisons byte by byte are right. A dragged window averages 119.5 and 119.6 frames a second, the slowest 1% are 98 and 106, the first within a minute of the start.
- [Host] 74 tests pass.

## 27.3-1.0.16 (2027-01-02, only on trial, once)

**The Surface started with memory pages of 16 KB for the first time, and at the first try.** The code is that of 27.3-1.0.15, with the start argument `surface-pages=16` and nothing else. It could only be on trial, and the restart brought 27.3-1.0.15 back by itself.

- [Measured] All 42 kinds of drivers are there, 16.31 GB can be used, and pictures and films are as before. The user looked at the desktop and found it fine by and large.
- [Measured] Whether memory is right: all 12 cores took, gave back, protected and shared memory at once, more than twenty thousand checks in two rounds, none wrong. 18 GB were written, so that the system compressed and moved 8 to 9 GB to the disk, and all of it came back right. Programs that were changed are still refused.
- For the speeds see 27.3-1.0.17.
- [Host] 73 tests pass.

## 27.3-1.0.15 (2027-01-02)

**3D pictures take about 17% less time, the system cache is on from the start, and large pictures come sooner after a rest.** The 465 MB that 27.3-1.0.14 lost are back.

- **The new way to draw 3D** is kept for the first time (how it works: see 27.3-1.0.14). A picture of the test scene takes 5.77 ms instead of 6.91.
- **The system cache is on by default.** The chip has a cache that everybody shares. Linux gives the GPU 7.5 MB of it at the start, and so do we now. The start argument `surface_gpu_cache=0` or `debug.surface_gpu_cache=0` turns it off. Reading ahead showed no gain and stays off.

| [Measured] In one start, with the cache off and on | Off | On |
| --- | ---: | ---: |
| A picture of the 3D test scene | 6.90 ms | **6.73 ms** |
| Reading 256 MB, 16 bytes per thread | 112.7 GB/s | **120.3 GB/s** |
| Writing 256 MB, 16 bytes per thread | 71.1 GB/s | **74.3 GB/s** |
| Reading the same 2 MB again and again | 261 GB/s | **304 GB/s** |
| Writing the same 2 MB again and again | 51 GB/s | **139 GB/s** |

- **The desktop does not change:** [Measured] with four drags of a window each, in turn, the slowest 1% are between 108 and 114 frames a second both with it off and on. What 27.3-1.0.11 says about it getting worse does not hold.
- **It is still on after a hang and after sleep:** [Measured] the GPU hung twice and was back in about 0.05 s each time; the machine slept three times and had its network one second after waking. The cache was there each time, and 155 pictures compared afterwards were right.
- **The lost memory:** the internal disk's driver keeps one of its tables in macOS's own memory. The version before asked for a window of exactly 4 KB there, and the kernel gives none onto its own memory, so that step gave up. Now macOS's own memory is looked at in the ordinary way, and of the firmware's tables still only the part that is asked for. [Measured] 16.31 GB can be used, as on 27.3-1.0.13. The stand-in in the tests used to allow everything; now it refuses as the kernel does.
- **The system cache is written in one place.** The sound's and the GPU's drivers each did it by themselves, and at the same moment one could have undone the other's. The sound's three values are as before; nothing has been recorded with the microphones on this version yet.
- [Measured] After 3.2 s of rest, 12 pictures as large as the screen take 4.2 to 5.4 ms; it was 9 to 12 ms on 27.3-1.0.10.
- [Measured] Geekbench 7's Metal score is 21469 and **21519**, with everything as it starts. The best before, as it started then, was 21186.
- **All is ready for memory pages of 16 KB,** but this version still uses 4 KB. [Emulator] After a start with 16 KB that wrote files, a start with 4 KB from the same disk found them all right and nothing changed on the other partitions. Such a start can only be a version on trial and not one that stays.
- The shorter system call is taken out.
- [Host] 73 tests pass.

## 27.3-1.0.14 (2027-01-02, not kept)

**Back to 27.3-1.0.13 after three minutes: 465 MB less memory could be used.** All else worked, and the 3D part comes with the next version.

- **The lost memory:** this version has a new kernel in which a driver that looks at the firmware's tables is shown exactly the 4 KB that it asks for and nothing beside them. One of the tables did not open in that way, and the step that gets more memory gave up that part, as it should. [Measured] `debug.surface_more_memory` says `why=4 data=0`, and `why=0 data=465` before. The emulator has no such tables, so it could not show this.
- **The shorter system call gains nothing.** Changing the stack pointer less often on the way into the kernel and out saves 28 cycles in a loop by itself. In real system calls, ten runs each in turn within one start, it is 108-113 against 110-111 ns. The change will be taken out.
- **The new way to draw 3D works:** when what is drawn at once is just larger than the memory on the chip, it used to be cut in two, and each half went through all the triangles. Now the driver tries a picture without cutting now and then, and changes only after it was faster three times. [Measured] A picture of the test scene takes 5.77 ms instead of 6.91, 16.6% less, and looks the same. Of 135 kinds of drawing 2 are chosen wrongly instead of 8, and none is clearly slower; in 60 s at 120 Hz no picture was late.
- [Host] 72 tests pass.

## 27.3-1.0.13 (2027-01-02)

**The GPU fills buffers more than twice as fast.** When a program sets a large piece of memory to one value with `fillBuffer`, it got only half the speed before.

| [Measured] Both drivers side by side | 27.3-1.0.12 | 27.3-1.0.13 |
| --- | ---: | ---: |
| Filling 256 MB | 32.3 GB/s | **70.0 GB/s** |
| Filling 1 MB | 31.5 GB/s | **59.5 GB/s** |
| Filling 64 KB | 23.0 GB/s | **38.0 GB/s** |

- **The cause:** the GPU's 2D unit does the filling. It was given one row of pixels at a time, and most of each part that it works on was empty. Now it gets rectangles of many rows. Copies are as they were.
- The GPU can write about 71 GB/s to memory, so filling has reached its limit.
- [Measured] 3000 fills and copies at random places and of random lengths were compared byte by byte, and none was wrong. All 372 tests of upstream's conformance program pass; the known one that passes only sometimes did so this time. 86 groups of random kernels give the same results as before.
- [Measured] A dragged window averages 119.5 and 119.7 frames a second, the slowest 1% are 92 and 114; the 92 is the first run within a minute of the start, in which one frame took 26 ms.
- [Host] 69 tests pass.

## 27.3-1.0.12 (2027-01-02)

**The first touch after a rest is quicker.** When a program uses the GPU again after some seconds, the clock goes to the top at once and does not have to work its way up from the lowest step.

| [Measured] Time of a short job, compared with full clock | 27.3-1.0.10 | 27.3-1.0.12 |
| --- | ---: | ---: |
| 0.5 ms of work after a rest of 1.7 to 3 s | 5.2-5.3 times | **2.1-2.2 times** |
| 2 ms of work after a rest of 1.7 to 3 s | 4.5-5.5 times | **1.3 times** |
| 8 ms of work after a rest of 1.7 to 3 s | 2.0-2.5 times | **1.07 times** |
| 30 ms of work after a rest of 1.7 to 3 s | 1.3 times | **1.02 times** |
| 2 ms of work every 300 ms | 1.12 times | 1.27 times |

- Only a job that a program hands in after 150 ms or more without one lifts the clock; 50 ms later the work decides as ever. The desktop's own small pictures do not lift it. The last row is a little slower because such work used to hold the clock at the top for good.
- [Measured] While the desktop is still, the GPU stays at its lowest step, without one lift in two minutes. On the battery the whole machine went from 13.1 to 6.6 to 5.2 W and was still falling; after a long rest it was 4.7 W before.
- **A control center can read more:** the clock of both groups of cores, the GPU's clock, load and temperature, the disk's temperature and health, and what the battery holds when full. All of it is for reading only, by any program, without an administrator.
  - The clocks are those the driver has set. Six cores share one clock, so there is none for a single core.
  - The disk is asked for its health by one standard command that only reads, when somebody wants to know and the disk has nothing else to do, ten seconds apart at the least. If it refuses once, it is not asked again in that start. There is no serial number. [Measured] A copy of 3 GB takes 1.56 and 1.60 s alone, and 1.62 s with the health read beside it.
  - No source was found for the power that the GPU takes.
- **The processors' own share of the system cache is not on.** Linux gives the processors 7.5 MB of it at the start; here the size reads 0. Whether turning it on helps is not known. This version only looks.
- [Measured] A dragged window averages 119.6 to 119.7 frames a second, the slowest 1% are 102, 103 and 113. The entry before says that the slowest frames get worse with the system cache on; the same figures now came up with it off, so that difference is not established.
- [Host] 69 tests pass.

## 27.3-1.0.11 (2027-01-02)

**The system cache is really on for the first time.** That 27.3-1.0.8 to 1.0.10 started again as soon as a switch was touched was a null pointer of ours and had nothing to do with the hardware.

- **The cause:** the graphics driver's main object is made of zeroed memory in the kernel, and no constructor runs. The new code had a reference that only a constructor sets, so it was always null, and the kernel stopped before any register was touched. The "cause" that earlier entries were waiting for is this one.
- **Why no test saw it:** the tests made the object in the ordinary way, and its constructor ran. Now they make it of zeroed memory too, and fail on the old code with the same null pointer. They also look at the first value of every member of the object; nothing else was found.
- **The switches are still off by default,** and off again after a restart. Before they can be on by default, recovery of the GPU, sleeping and waking, and the order with the sound driver have to be looked at.

| [Measured] 256 bytes in a row per thread, in one start | Off | Reading ahead only | Reading ahead and system cache |
| --- | ---: | ---: | ---: |
| Reading shared memory | 49.7 GB/s | 50.3 GB/s | **67.6 GB/s** |
| Writing shared memory | 21.8 GB/s | 21.8 GB/s | **39.2 GB/s** |
| Copying by a kernel | 42.1 GB/s | 42.1 GB/s | **45.0 GB/s** |
| Random reads within 256 MB, a second | 230 million | 230 million | **300 million** |
| Random reads within 16 MB, a second | 690 million | 690 million | 690 million |

- The reads and writes of this table are of a slow kind; not everything gains that much. Reading ahead by itself showed no gain.
- [Measured] With both on, Geekbench 7's Metal score is 21518 and 21596. The best before was 21186, with both off. It was not run with them off on this version, so how much of these not quite 2% is chance is not known.
- [Measured] As it starts, with both off, a dragged window averages 119.7 frames a second and the slowest 1% are 108 and 115, as before. With the system cache on the average is 119.5 to 119.6 and the slowest 1% fall to 98 and 102, with reading ahead as well to 93. These are few runs, but each was lower, so it is not on by default yet.
- [Host] 69 tests pass.

## 27.3-1.0.10 (2027-01-02)

**The first picture after a pause takes half the time.** The graphics driver's part inside the kernel is TurnipMetal 1.2.0 now as well, the same version as the driver and the compiler again.

- **A picture that stood still for some seconds no longer has its memory laid out anew.** The memory of windows and layers used to be taken from the GPU as soon as it was idle, and was given back page by page when it was needed. Now it stays, and is taken back only when the system runs short of memory.
- A submission no longer waits for another program to lay out a large picture.

| | 27.3-1.0.9 | 27.3-1.0.10 |
| --- | ---: | ---: |
| 12 pictures as large as the screen, after 3 s without use | 19-23 ms | **9-12 ms** |
| Clearing a picture of 204 MB, after 3 s without use | 21 ms | **11 ms** |
| The first use of such pictures while memory is short | 90 ms | **26 ms** |

- The 7 to 8 ms that remain have nothing to do with memory: ordinary textures take them too. Most likely the GPU's clock is still at its lowest step after the rest.
- **The switches for the system cache and for reading ahead can be tried again,** but each step touches one register only, and says so in the journal on the disk before it does. What has not been tried step by step is still refused, and by default nothing is touched.
- The count at the start of what lies beside the firmware's page tables is finer, in preparation for memory pages of 16 KB.
- [Measured] The contents of 379 pictures, at rest and while memory was short, were compared pixel by pixel, and none differed; 155 more after sleeping and waking were right too. The GPU is back 0.05 s after a hang. Upstream's conformance program is as before: of 372 tests only the known one is unsteady. A dragged window averages 119.6 frames a second, the slowest 1% between 101 and 114.
- [Measured] Beside a heavy job of 1.5 s a small job takes 0.50 ms (median), and 0.48 ms without it.
- **Memory:** the pictures' memory stays in use now, 86 MB at rest, and 0 after memory ran short. How much it is after hours with many windows is not known yet.
- **A known limit:** a job that is running on the GPU does not see what the processor writes into memory meanwhile. To wait for the processor it has to use `MTLSharedEvent`. It was always so; now it is understood.
- [Host] 68 tests pass.

## 27.3-1.0.9 (2027-01-02)

**The graphics driver is TurnipMetal 1.2.0 now; Geekbench 7's Metal score is 21186, 20720 before.** The driver and its compiler are new, the part inside the kernel is as before.

- 50 of upstream's 76 commits are taken: 17 for speed and 33 that correct errors, in mathematical functions, calls between libraries and the order of submissions among others. Six that change the kernel part come later by themselves.

| | 27.3-1.0.8 | 27.3-1.0.9 |
| --- | ---: | ---: |
| Products by Apple's matrix instructions, 32-bit floats | 193-389 billion a second | **292-560 billion** |
| Products by Apple's matrix instructions, 16-bit floats | 368-741 billion a second | **504-895 billion** |
| Writing a picture that may be viewed in another format, RGBA8 | 18.5 billion pixels a second | **29.8 billion** |
| Writing a picture that may be viewed in another format, RGBA16F | 9.1 billion pixels a second | **21.6 billion** |
| Making a picture of 2048 x 2048 | 1.04 ms | **0.28 ms** |
| Making and filling a buffer of 1 MB | 0.25 ms | **0.10 ms** |

- **Pictures that may be viewed in another format are compressed now.** They were not before, which made them slow. One that is pure noise and cannot be compressed is read 10% to 22% more slowly; real pictures mostly can be, but that was not measured.
- **The switches for the system cache and for reading ahead are out of use.** At the first try each of the two that came with 27.3-1.0.8 had the machine start again, back by itself in about a minute, with nothing damaged. Whatever is written to them is refused now and no register is touched, until the cause is known.
- **A shader that cannot be read says why.** It used to be called a lack of memory in every case.
- In preparation for trying memory pages of 16 KB: the graphics part inside the kernel works with both sizes, and the start counts what lies beside the firmware's page tables. With the 4 KB pages of today none of this changes anything.
- [Measured] One of the 372 tests of upstream's conformance program passes only sometimes, the others always; 86 groups of random kernels give the same results as an M4 Pro. The unsteady one: a program that asks only after the commit to be told that its picture was shown is not told for 1 to 4 of 1000 pictures, in 8 of 12 runs. By upstream's description such a program was never told before this version. At the commit another thread hands the picture over, and sometimes it is quicker than the program's request. To avoid that, every picture of every program would have to wait a little, so it stays as it is; programs that ask before the commit, which is the usual way, are not affected. Desktop, films and text recognition work. A dragged window averages 119.7 frames a second, the slowest 1% are 110 and 113; in the first run just after the start one frame took 34 ms.
- [Host] 68 tests pass.

## 27.3-1.0.8 (2027-01-02)

**Computing on the GPU reads memory much faster; the Metal score of Geekbench 7 went from 15383 to 20720.** The first new graphics driver since 27.3-0.0.20.

- **Buffers that are only read go through the texture unit.** The GPU's arithmetic was always full (4.13 trillion 32-bit operations a second, 99% of what it can do); reading memory was slow. Our compiler used one kind of instruction for every buffer, and even with the data in the cache it gives a third of what the texture unit does. Kernels now read such buffers through the texture unit. Guoguang's driver does the same on the chip before this one; none of its code is used. The patch is `drivers/gpu/turnip/patches/0013`.
- **Whatever is not certain stays as it was.** A buffer goes the new way only if Metal's compiler marks it as not overlapping another one, and if it is clear where every write of the kernel goes. What is really bound is looked at again at each dispatch. `TURNIPMETAL_BUFFER_VIEWS=0` in a program's environment turns it off for that program.
- **A changed compiler no longer gets what the old one made.** macOS keeps compiled shaders on the disk but does not know which compiler made them: an old and a new driver were each handed the other's, and neither could use them. The compiler's identity is now part of the key. The patch is `0014`.
- **Each version's driver has its own compiler.** The copy for the system's compiler service had a fixed name, so going back to an older version would have paired the wrong two. Now old and new lie side by side, and going back is safe.
- **The system cache and reading ahead can be tried.** The chip has a cache that everybody shares; Linux gives 7.5 MB of it to the GPU, and we never turned that on. This version has the switches, off by default: `debug.surface_gpu_cache` and `debug.surface_gpu_prefetch`, and `debug.surface_gpu_far` to look first without changing anything.

| Kernels (a second) | 27.3-1.0.7 | 27.3-1.0.8 | |
| --- | ---: | ---: | ---: |
| Convolution, 16-bit floats | 470 billion | 998 billion | 2.1 times |
| Convolution, 32-bit floats | 250 billion | 446 billion | 1.8 times |
| Product of 1024 x 1024 matrices, 16-bit floats | 1.12 trillion | 2.19 trillion | 1.9 times |
| Product of 1024 x 1024 matrices, 32-bit floats | 590 billion | 860 billion | 1.5 times |
| A fluid's pressure, in buffers | 4.27 billion cells | 7.24 billion cells | 1.7 times |
| Blur, filters, particles, light paths | | | no change |
| Matching by bits | 13.7 billion pairs | 13.1 billion pairs | about 5% slower, as much as it varies |

- [Measured] 700 random kernels with new seeds, 3500 results: the same bytes both ways, and the same as on an M4 Pro. Upstream's conformance program passes all 360 tests.
- [Measured] Desktop, films and text recognition work. A dragged window averages 119.7 frames a second, the slowest 1% are 102 and 114, as before. At the first start all shaders are compiled again; the desktop was not noticeably later.
- **Slower in one case:** when each thread reads a long piece in a row from memory and the compiler cannot see how far apart the threads are, by about a fifth. Where it can see that, the old way stays.
- [Host] 67 tests pass.
- **Not known:** buffers over 2 GB have a rule but were not tried on the Surface. The switches for the system cache have not been turned on yet.

## 27.3-1.0.7 (2027-01-02)

Includes 27.3-1.0.6, which was not kept.

- **The processor's temperature can be read.** `sysctl debug.surface_heat` gives the hottest sensor in tenths of a degree, -1 while it is not known, and needs no administrator. A small tool for the menu bar that is being made, the Surface Control Center, uses it. The clock driver has the value anyway, so reading it touches no sensor.
- **Two switches had one name.** Since 27.3-1.0.4 there were two called `debug.surface_memory`, and only one of them was found by name. The one about the memory beside the window is now `debug.surface_more_memory`.
- [Host] 66 tests pass. The core kernel is the same as in 27.3-1.0.5.
- [Measured] 51-62 °C just after the start and about 38 °C at rest, readable by an ordinary user. Both switches are found by name. A system call, a file query, a new thread and new memory take the same time as with 27.3-1.0.5; all devices work, and nothing crashed.

**Where the time of a system call goes**

The README used to say that most of the gap to a Mac was the processor's own way into the kernel and back. That was wrong and is corrected. [Measured] step by step inside the kernel of 27.3-1.0.5, with a driver that was only ever on trial; 436 cycles in all:

| Step | Cycles |
| --- | ---: |
| The processor's own way in and out | 53 |
| Changing between two stacks | 20 |
| Saving and restoring 31 registers and the state of the crossing | 36 |
| Saving and restoring 32 vector registers | 34 |
| Signing and checking the thread's state | 84 |
| Pointer authentication on and off (only for programs that are not arm64e) | 48 |
| Booking the time, and the kernel's own code | about 128 |
| In the program | about 32 |

The signature and pointer authentication are protections; they stay.

**Not kept**

- **27.3-1.0.6 was to make system calls 5% faster, and did not.** Every way into the kernel and out of it books the time that has passed, with two memory barriers. In a loop of its own, `dmb ish` takes 3.0 cycles after a store and the `dmb ishst` we use takes 10.7, so it was changed. On the Surface a system call then took 111 ns, against 108-109 before: slightly slower. What a loop of its own showed does not hold on the real path. Patch `0037` is out again.

## 27.3-1.0.5 (2027-01-01)

- **All of the 15.2 GB can be used a few seconds after the start, and not only after 3 minutes.** The 465 MB that the firmware had used for its start were taken only after the desktop had been there for 3 minutes, in which they were watched. Now the kernel remembers what they are as soon as it starts, compares them one second after the desktop is there, and takes what has not changed. That covers the time in which every driver starts its device, when one is most likely to write there.
- What has been read leaves the processor's caches at once, so a device that writes past them is noticed as well.
- There is a pause after every 16 MB that are taken, not after every one.

| After the kernel has started | 27.3-1.0.4 | 27.3-1.0.5 |
| --- | ---: | ---: |
| the desktop is there | 2.66 s | 2.65 s |
| 14.7 GB | about 10 s | — |
| all 15.2 GB | about 3 min 15 s | **5.4 s** |

- [Measured] 14 GB written and read back byte by byte, three times, with films, text recognition, the GPU, large files and the network at the same time: all right, and no crash.
- [Host] 66 groups of tests pass, with a new case: tables and writes that come only after the first look.
- **Not known:** a device that writes only now and then would have been noticed within 3 minutes, and is not any more. With 27.3-1.0.3 and 1.0.4 the memory was watched four times for 3 minutes, and not one page changed. Nothing was plugged into the Surface then.

## 27.3-1.0.4 (2027-01-01)

**macOS can use 15.2 GB of memory instead of 12.9.** With the work of 27.3-1.0.1 and 27.3-1.0.3, which were not kept, and of 27.3-1.0.2, which was used for a quarter of an hour.

The machine has 16 GB, in two parts. Until now only the largest free piece of the upper part was used, and the rest lay idle. Now:

| From | Size | When |
| --- | ---: | --- |
| that piece, a little larger | 62 MB | at the start |
| what the firmware calls free: 1014 MB below that piece, and 723 MB below 4 GB | 1737 MB | about 5 s after the desktop, within 2.5 s |
| the firmware's programs for the start, which nobody runs any more | 44 MB | with those |
| and their data | 465 MB | after 3 more minutes of watching |

- **What is in use is not taken.** The firmware set up both of the units that translate addresses for devices (SMMU), and the hardware goes on reading their tables. All of these are looked up before anything is taken, once at the very start and once more when our drivers run, and they stay. On this machine they turned out to lie in memory that the firmware keeps for itself, which is never taken anyway. 524288 entries name only 146 tables.
- **The last part is watched first.** For 3 minutes the firmware's data is compared with what it was, every 5 seconds. What changes stays, with 1 MB on both sides. Measured: not one page ever changed.
- Of the remaining 0.8 GB, 128 MB are kept for Wi-Fi, 128 MB for an external display and 44 MB for the built-in one. The rest belongs to the firmware, the secure system and other processors.
- `sysctl debug.surface_more_memory` shows what each step brought. `surface-memory=0` in the boot arguments turns all of it off.

**Results**

| Test | Result |
| --- | --- |
| Memory that the system says it can use | 16,312,995,840 bytes, 15.19 GB |
| 14 GB written and read back byte by byte, 9 times, with films, text recognition, the GPU, large files and the network at the same time | all right, no crash; as little as 3 MB were free |
| Films with one or two pictures missing under that load | 3 of 62; with 27.3-1.0.0 it was 4 of 56 |
| Time of a start | still 2.7 s from the kernel to the desktop |

- When the memory is completely used up a film misses a picture now and then. That was so before, and has nothing to do with this change.
- When the desktop comes, 2.7 s after the kernel started, there are 13.0 GB; 14.7 after about 10 s, and 15.2 after about 3 minutes and 15 seconds.
- The speed of the memory, and the time to start a program or a thread, are as before. New memory is about a tenth slower to use: 2.2 to 2.35 us for 16 KB instead of 2.08. Why has not been looked into.
- [Host] 66 groups of tests pass. A new one has a model of the machine's memory with tables of every format, and checks that no page in use is ever given away.
- [Emulator] The running system took over 3 GB without a crash. Filling the memory there and reading it back did not get to its end: there is too little room for swapping, and the system ended the program. That was done on the Surface instead.

**The versions that were not kept**

- **27.3-1.0.1**: the memory was there, but programs that use the GPU crashed as soon as they drew. The kernel goes by a range of addresses to tell memory from a device's registers; the new pages are outside of it, and the GPU's memory was mapped like registers. There was a second place of this kind in the code that cleans the caches, which was changed as well.
- **27.3-1.0.2**: with that repaired, 14.7 GB. The last 465 MB were not taken, because tables were counted more than once and that passed a limit of ours.
- **27.3-1.0.3**: the kernel stopped when it took the last part. A temporary view of that memory, for the comparison, had not been given up first. The machine went back to 27.3-1.0.2 by itself.

**Corrections**

- The page tables of the system's libraries "sooner" of 27.3-0.10.29 had not been built into the kernel. They are in it only since 27.3-1.0.1. A small program still takes about 1.17 ms to start, so this brought nothing that can be measured. A build now stops when the kernel's source does not match the patches.
- Since 27.3-0.10.9 the kernel's source could not be prepared from the beginning as the repository says, because one patch stood in the wrong order. That is corrected.

**Not known:** external displays, USB devices and Thunderbolt disks were not connected and have not been tried with this version. A deep check of the file system cannot be completed, since this machine has no secure chip of Apple's; the system's own check at the start found nothing wrong.

## 27.3-1.0.0 (2027-01-01)

**The first official version.** The code is that of 27.3-0.10.39; only the version number is new.

- macOS 27.3 starts from the internal SSD, beside Windows. The display, touch, sound, cameras, Wi-Fi, Bluetooth, USB, Thunderbolt disks, the GPU, the NPU, video in hardware, battery and fan work, and so does one external display. The [README](../../README.en.md) has the details and the results of each.
- The 499 source files that we wrote ourselves say their license and whose they are. Eight of them said MIT by mistake and are now under BSD-2-Clause-Patent. Files that follow or adapt the code of others go on naming them.
- The README no longer says that external displays do not work, and has two more known problems: Intel programs do not run, and macOS must not be updated.
- [Measured] It starts on the Surface with all 42 kinds of drivers and without a crash. Films are right with no picture late, the text in a picture is read correctly, Wi-Fi is on, and the external display comes up with the start at 4K and 30 Hz.
- [Host] 65 groups of tests pass, and did so in a fresh clone of the repository when the copyright lines were in. Compared with 27.3-0.10.39, only the version number and comments differ in the source, and the XNU kernel itself is the same to the byte.

**Not working or not tried:** sleep is on trial and off by itself. The keyboard cover has not been tried. Thunderbolt and USB4 docks, sound through a display, and two displays at once do not work. Windows has not been started from the start menu on the Surface yet. There is no record of 24 hours without a restart.

This is source code for developers. It has only been verified on one Surface Pro (SKU 2076), and there is no guide yet for installing it on a Surface from the beginning.

## 27.3-0.10.39 (2027-01-01)

- **After a plug the display is dark for a shorter time when the dock makes it go on, off and on.** When the picture has just come up, a dock sometimes lets the link go for a moment and then asks for it again. That was noticed only after some seconds, and the whole display was taken from the system and added again. Now it is looked at ten times a second, only the link is made anew, and the system does not hear of it: no window is moved, and the last picture goes on.
- Only a display that is lost again and again, does not answer any more, or comes back slower counts as pulled.
- [Measured] The display was made to lose its link twice. Each time the link was there again about 0.16 s after that was noticed, the system had both screens all along, and the picture was whole with nothing late.
- [Measured] After a plug made by resetting the connector it is 4K at 30 Hz as before. The built-in panel, films and reading text work as before, without a crash.
- [Measured] The dock was really pulled and plugged several times, and the display came back each time. The dock did not let its link go in these, so how long that takes in real use is not recorded yet.
- [Measured] **The lower USB-C port works too**: 5.4 Gb/s on each lane at the first try, 4K at 30 Hz, whole pictures and none late.
- [Host] 65 groups of tests pass, with four new cases: a link that comes back, one that does not answer any more, one that is slower afterwards, and one that is lost again and again.

## 27.3-0.10.38 (2027-01-01)

- **The resolution is no longer lower after the dock was plugged in again.** With 0.10.37 the display came back by itself when the dock was pulled and plugged, but only with 1080p at 60 Hz instead of 4K at 30 Hz. A dock first says that a display is there, and some tenths of a second later that it has looked at it. We asked for its abilities in between, and it offered half of its rate and stayed with that until the next plug. Now we wait for the second word, for 2.5 seconds at most.
- **When a dock in use says that it can do more, the link is made anew by itself.**
- [Measured] After the start, and after two plugs made by resetting the connector, the link had 5.4 Gb/s on each lane and 4K at 30 Hz. All five modes had whole pictures, and none was late.
- [Measured] With the dock really pulled and plugged in again, the display came back by itself, still in 4K at 30 Hz.
- [Host] 65 groups of tests pass, with two new cases: a dock that offers less at first and more later, and one that only has something to say.

## 27.3-0.10.37 (2027-01-01)

**External displays work.** This entry includes 27.3-0.10.33 to 0.10.36. It is about ordinary USB-C docks and adapters, not Thunderbolt and USB4 docks.

- **The link comes up.** Until now no signal arrived on the picture's lanes. In September 2026 Qualcomm corrected nearly all values and the order of the start for the picture's part of this chip, and ours were the ones from before. With the new ones both ends agreed at the first try. And the pair of lanes that USB 3 has is no longer touched.
- **The picture is no longer black or flickering.** The DisplayPort controller has a brake that is meant for compressed pictures, and it is on after a start. With it each refresh stood still after its first line. Now it is taken off before every picture.
- **Off and on again, and other resolutions, work.** Once it has sent a picture, the controller goes on believing that it does, and the second time nothing came up. Now it is reset before every start.
- The tools for the search have stayed. `debug.surface_usb4="screen x"` reads the sums that the display makes of the picture it gets, so that is known without looking at it. `debug.surface_screen` reads and writes the display engine's registers. Both are for root only, and a wrong word restarts the machine.

**Results**

With a 27-inch 4K display on an HDMI dock in the upper USB-C port:

| Test | Result |
| --- | --- |
| The link | two lanes of 5.4 Gb/s, at the first try |
| A start | the display comes on with the desktop, in 4K at 30 Hz |
| 4K at 30 Hz, 1080p at 120 and 60 Hz, 720p at 60 Hz | whole pictures in all of them, and none was late |
| Displays dark and woken again | works |
| Off and on three times | came up at the first try each time |

- [Measured] Whether the picture arrives is known from the display's own sums. They were the same 12 times in a row for the controller's test picture, so they can be trusted.
- [Measured] The built-in panel, films, reading text, sound and Wi-Fi work as before, without a crash.
- [Host] 65 groups of tests pass. The model of the display's part has the new rules: USB 3's pair of lanes must not be touched, and no picture may go out while the brake is on.
- The processor copies each picture to the display's memory, which takes about 6 to 14 ms in 4K. Nothing is copied while the picture stands still.
- 4K has only 30 Hz because this dock has no more: two lanes, and no compression.
- [Measured] Pulled and plugged while the system ran, the display came back by itself, but at a lower rate; see 27.3-0.10.38.
- Not tried yet: the lower USB-C port, other docks and displays, adapters with four lanes, and 8.1 Gb/s. Sound through the dock is not made yet.
- Known: the lowest rate, 1.62 Gb/s, did not come up when tried by hand. It is not needed in normal use.
- Values and order are from Linux's `phy-qcom-qmp-combo.c` with the patches 2306–2314 and 2347–2349 of omarchy-pkgs (72b9136), used as a specification only.

## 27.3-0.10.32 (2027-01-01, not taken)

- **Tried: the kernel's busy functions all begin on a cache line. Nothing got faster, and the change was taken back.** When the results were measured anew, new memory took longer than with 27.3-0.10.11 (1.9 µs instead of 1.6). Not one instruction on that way had changed, only the places of the functions, so the places were the suspect.
- [Measured] With the functions in line, a thread took 9.9 to 10.1 µs, new memory 1.9 to 2.0 µs and a program's start 1.15 to 1.16 ms, the same as with 27.3-0.10.31. The guess was wrong.
- [Measured] How long new memory takes depends on how much of the memory holds files at that moment: after they had been put out, it took 1.76 µs instead of 1.98 in the same start. The rest of the difference is not explained yet.
- [Measured] Making a thread differs by about a tenth between starts of one and the same version (9.9 to 11.1 µs), so a single start does not show a small difference.
- The results in the README were measured with 27.3-0.10.31.

## 27.3-0.10.31 (2027-01-01)

- **Several programs with small work for the GPU at the same time get 2.5 times as much done.** The GPU has four queues for jobs. Every program had one of its own, so that somebody else can interrupt a long job. But going from one queue to another takes 0.1 ms, and when programs hand in small jobs in turn, that came after every job and took longer than the job. Now the kernel remembers how long a program's jobs usually are. Programs whose jobs take less than 1 ms share a queue, and nothing has to change. A program with long jobs still has a queue of its own, and so has the desktop, which can go first at any time. This is a change to upstream's scheduler, `drivers/gpu/turnip/patches/0012`.

**Results**

Each program hands in a small computation, waits for it, and hands in the next:

| Programs at once | 27.3-0.10.30 | 27.3-0.10.31 | M4 Pro |
| ---: | ---: | ---: | ---: |
| 1 | 25168 a second | 29628 a second | 9792 a second |
| 2 | 9502 a second | **24239 a second** | 17968 a second |
| 12 | 9355 a second | **24842 a second** | 48344 a second |

- [Measured] 1 to 16 programs drew and computed at the same time, about 600 000 times altogether. Every byte of every result was compared and none was wrong; the pictures are the same as on a Mac.
- [Measured] The check of memory, animations, films, sound and NPU work, without a crash.
- [Host] 65 groups of tests pass, and so do all cases of upstream's scheduler and the new ones, which ran 342 times without a failure. [Emulator] A whole macOS starts up to the login window.
- Many programs that read HEIC photos at once are still slow: one reads 12 a second, twelve together only 16, and a Mac 73. This change does not help them, and the cause is not found yet.
- Tried: the video unit decodes HEIC photos. It works, but real photos took 523 ms and the processor needs 291, so it was not taken.

## 27.3-0.10.30 (2027-01-01)

- **Shutting down and restarting takes 4.5 s less.** The internal disk has Windows' partitions with FAT and NTFS, so at every start the system runs two helpers that recognize the formats of USB sticks. When the system goes down they are told to end, and do not. The system waits for 5 seconds and then ends them by force. On a Mac this happens only after a USB stick has been used; here it was every time. Now a very small service ends them as soon as the system goes down, but not while a volume with FAT or exFAT is in use. The rest of the time it sleeps and costs nothing. The files are in `userspace/quit`; install them once with `installer/internal/devices.sh --install`.

**Results**

| Test | 27.3-0.10.29 | 27.3-0.10.30 |
| --- | ---: | ---: |
| From the command to restart until the machine resets | 7.4 s | **about 2.9 s** |

- [Measured] While a disk with FAT or exFAT is in use, the two helpers are left alone, and files are read and written as usual.
- [Measured] A restart within the first half minute after a start still waits 5 seconds, because some of the system's own services are not ready yet.
- [Host] 65 groups of tests pass, one of them with a test of this service.

## 27.3-0.10.29 (2027-01-01)

- **A new process is made almost four times as fast, and shell scripts take a third less time.** After `fork()`, parent and child write to the same pages of memory at once, for example to the locks of malloc. The kernel copies each page first. The one that came too late used to sleep, 50 µs at least for every page, although the other needs a few microseconds for its copy. More than half of the 1.9 ms of a `fork()` went by like this. Now it looks again every 2 µs and sleeps only if it really takes long. Nobody waits like this for a page that is read from a disk. The kernel patch is `0034` (27.3-0.10.28).
- **Correction (27.3-1.0.4): what follows had not been built into the kernel then. It is there only since 27.3-1.0.1, and no gain could be measured.** A program that starts gets the page tables of the system's libraries sooner. With our pages of 4 KB these tables have thousands of entries, and every new program gets a copy. Each entry was looked up from the top of the tables, once to check it, once to copy it, and once more when the program ended. Now 512 entries of one table are looked up once. The kernel patch is `0035`.

**Results**

| Test | 27.3-0.10.27 | 27.3-0.10.29 | M4 Pro |
| --- | ---: | ---: | ---: |
| `fork()` | 1870 µs | **380 µs** | 430 µs |
| `fork()` until the child has ended | 2018 µs | **about 530 µs** | 610 µs |
| Start `/usr/bin/true` until it has ended | 1038 µs | **990 µs** | 644 µs |
| Shell script, 300 rounds, each runs `sed` and `awk` | 1.47 s | **1.01 s** | 0.69 s |

- [Measured] The checks of memory and page tables, animations, films, sound and NPU work, without a crash.
- [Measured] On 27.3-0.10.27, ten minutes of everything at once: 231 rounds of encoding and decoding films, Live Text 694 times, 185 times written to the disk and compared, tests of GPU and memory beside them. Not one failed, with the processor at about 56 °C.
- [Host] 65 groups of tests pass. [Emulator] A whole macOS starts up to the login window.
- The start of a program is still slower than on a Mac. The time goes evenly into mapping small pages; that is the price of 4 KB, for the processor has no pages of 16 KB.

## 27.3-0.10.27 (2027-01-01)

- **The system no longer calls the internal disk a disk image.** Disk Utility and `diskutil` now say internal, physical, PCI-Express. It had to be a virtual disk, because at the start APFS asks a real one for a hash that iBoot hands over, and we have none. It asks once, when it opens the system volume. So the disk now gets its real name when the Data volume is there.
- The SMART status still says "not supported".

**Results**

- [Emulator] A whole macOS starts up to the login window.
- [Measured] All volumes are mounted; animations, films, sound and NPU work, without a crash.
- [Host] 65 groups of tests pass.

## 27.3-0.10.26 (2027-01-01)

- **HEVC with 10 bits (HDR films) is now encoded by the video unit instead of the CPU.** So a film in HDR is exported 30 to 70 times as fast. Upstream encodes 8 bits only, and the system made 8 bits of the pictures before they came to us. So it was not only slow: the fine steps of a slope were lost already. Now the unit gets pictures with 10 bits as they are, and the film stays one with 10 bits. This goes up to 4096 × 2160; the CPU encodes larger ones as before. At the first film with 10 bits after a start, the driver tries itself on ten small pictures. If that fails, the CPU encodes all of them.
- **An exported film says which colours it has.** A film that the hardware had encoded, with 8 bits or 10, did not say whether it was BT.709 or BT.2020, and a player had to guess. Now primaries, transfer curve and matrix are in the file. A film in HDR also has the brightness of the screen it was made on, and its own.
- **Repaired: after a restart there could be 60 Hz only, and for good.** To be safe, a new version leaves a note, "trying", when it goes to 120 Hz for the first time. The note became "ok" only after the desktop had been on for a minute. If the display went off soon after the first start, the note stayed, and every later start of that version stopped at 60 Hz. Now three minutes with the display off count, too. If the note is left all the same, only the next start has 60 Hz, and the one after it tries again.
- 27.3-0.10.25 had the first two, 27.3-0.10.26 added the refresh rate.

**Results**

A film of slopes is encoded, decoded by the CPU, and compared with what went in. "Steps" counts how many of the 1024 values of brightness can still be told apart; with 8 bits there are about 256:

| Test | 27.3-0.10.24 | 27.3-0.10.26 | M4 Pro |
| --- | ---: | ---: | ---: |
| 1920 × 1080, 10 bits, encoded in a second | 7 pictures | **509 pictures** | 266 pictures |
| 3840 × 2160, 10 bits, encoded in a second | 4 pictures | **125 pictures** | 95 pictures |
| 1920 × 1080, how close to the original (PSNR) | 53.6 dB | **63.1 dB** | 64.3 dB |
| 1920 × 1080, steps | 759 | **894** | 895 |
| Colours that the file names | none | BT.2020, PQ | BT.2020, PQ |

- [Measured] Sizes from 256 × 256 to 4096 × 2160, upright films and three films at once had no lost and no bad picture. The system's converter exports H.264 and HEVC, and another program also reads Main 10, BT.2020 and PQ.
- [Measured] Encoding with 8 bits, decoding, animations, sound and NPU work, without a crash.
- [Host] 65 groups of tests pass. How a picture lies in memory was compared with Linux's description for 4556 sizes, without a difference.
- The helper program has changed. Install it again once with `installer/internal/video.sh --install`.

## 27.3-0.10.24 (2027-01-01)

- **The memory of windows and web pages is ready sooner.** Every window, layer and tile of a web page is painted into a kind of memory called IOSurface. The first painting went into the kernel once for every 4 KB, 1024 times for a picture of 1024 × 1024. The 16 KB at once of 27.3-0.10.8 had left this memory out. Now 64 KB are prepared at once, because a picture is always painted as a whole. Kernel patch `0032` (27.3-0.10.23).
- **Graphics memory that is given back no longer keeps others waiting.** What the GPU remembers of addresses was cleared page by page, 256 times for 1 MB. Until that was done no other program could get graphics memory or hand in drawing. Now everything is cleared with one command if there are more than 32 pages, as Linux does for this GPU.
- **A wait of a few microseconds no longer puts a thread to sleep.** Drivers often wait 1 to 10 µs for the hardware. The kernel did not know how long this processor takes to wake up, so it always put the thread to sleep, and it was back after 30 to 50 µs. Now waits of up to 10 µs are spent on the processor, as on a Mac, and Apple's own drivers gain from it too. Kernel patch `0033`.

**Results**

All measured on a quiet machine, the middle value of many runs:

| Test | 27.3-0.10.21 | 27.3-0.10.24 | M4 Pro |
| --- | ---: | ---: | ---: |
| First use of 4 MB of picture memory | 712 µs | **409 µs** | 178 µs |
| First use of 16 MB of picture memory | 2855 µs | **1690 µs** | 551 µs |
| A tile of 1024 × 1024: made, painted twice, drawn by the GPU, given back | 1981 µs | **1109 µs** | 442 µs |
| A tile of 512 × 512, the same steps | 407 µs | **300 µs** | 241 µs |
| A graphics buffer of 1 MB, made and given back | 180 µs | **74 µs** | 3.4 µs |

- [measured] Apps do not open noticeably faster. Most of that time is the programs' own work.
- [measured] The memory check, 2 GB of random writes read back, animation, video, sound and the NPU are fine, and nothing crashed.
- [host] 65 groups of tests and the graphics core's own tests pass. [emulator] The complete macOS starts up to the login window.
- A new graphics buffer still takes much longer than on a Mac. There the memory is probably prepared only when it is used (inferred); here it is prepared at once.

## 27.3-0.10.19 to 27.3-0.10.21 (2027-01-01): tried and taken out again

- While a film plays the GPU is busy for a third of the time, and runs at its highest clock of 1350 MHz all the same. These versions tried to lower it to what the film needs, to save power. The clock went down and no picture was late. But in five minutes each with and without it the GPU was at 44 to 45 degrees both times, so no difference could be measured, and the clock changed more than ten times a minute. What brings nothing does not stay: 27.3-0.10.22 is without it.

## 27.3-0.10.18 (2027-01-01)

- **The graphics clock goes up sooner when something moves after a pause.** With nothing to draw the GPU runs at 310 MHz, and the driver looked at the load every 50 ms to decide whether it should go faster. At that clock a picture takes more than 10 ms, and the panel has 8.3 ms for one. Now 5 ms of work within such a time are enough, and the GPU goes to its highest clock at once. Small things such as a blinking cursor or a clock do not count.
- When a core wakes the driver for a higher clock, the memory's clock goes up with it instead of at the next look.

**Results**

- [measured] The same piece of work drawn 24 times after a pause of 2 s takes about 40 ms instead of 53, and after 4 s about 39 ms instead of 64. At full speed all the time it is 29 ms. An M4 Pro slows down after a pause in the same way.
- [measured] The memory check, animation, video, sound and the NPU are fine, and nothing crashed.
- [host] 65 groups of tests pass.

## 27.3-0.10.17 (2027-01-01)

- **The clock goes up sooner when work begins after a pause.** With little to do the processor runs at 900 MHz, and the driver that governs the clock looks at the load every 20 ms. Work that began in the middle of such a time did not look like much, and the clock went up only at the next look, so the first milliseconds after a click were very slow. Now a core that has worked for 3 ms for something in the foreground wakes the driver at once. The clock goes to 3.4 GHz, and 8 ms later to the highest level. Work in the background does not do that. Kernel patch `0031` uses the timer that XNU has for Apple's own governor. It does not run while a core rests.
- 27.3-0.10.16 had this first. 27.3-0.10.17 corrects one thing: after the change the load is counted anew, without the rest before it, so the highest level comes about 10 ms earlier.
- **Wi-Fi 7 is shown correctly** (27.3-0.10.16). On a Wi-Fi 7 network with 160 MHz, System Information said 802.11ax and 80 MHz. Today's access points announce 160 MHz in another way, which we did not know, and 802.11be was not recognized at all. Only the display was wrong, never the connection.

**Results**

Work that begins after a pause of half a second, compared with full speed:

| Test | 27.3-0.10.15 | 27.3-0.10.17 | M4 Pro |
| --- | ---: | ---: | ---: |
| 4 ms of work at full speed | 17.9 ms | **7.0 ms** | 9.2 ms |
| 40 ms of work at full speed | 55.4 ms | **44.0 ms** | 68.9 ms |

- [measured] Calculator, TextEdit, Terminal and other apps each open about 10 ms faster.
- [measured] With the display off and nobody using the machine it happens once in 8 seconds on average, so it should cost little power (inferred; the watts were not measured).
- [measured] 8 GB went over Wi-Fi from the Surface in one go. The sums at both ends agree, and there were no transfer errors.
- [measured] The memory check, animation, video, sound and the NPU are fine, and nothing crashed.
- [host] 65 groups of tests pass, with one new test each for the clock and for Wi-Fi. [emulator] The kernel of 27.3-0.10.16 starts up to the login window; 27.3-0.10.17 has the same kernel.
- A few things were looked into and need no change: the graphics reach their theoretical limit in calculations (4.1 TFLOPS in single and 8.1 in half precision), memory is compressed by Apple's assembly code, and the network's delay is the same as that of a Mac on the same router.

## 27.3-0.10.15 (2027-01-01)

- **Random reads from the internal SSD are more than twice as fast.** This Samsung PM9C1b has no memory of its own. Before it can read anything it has to look up where that is, and it keeps that table in its flash, so every random read took a second look at the flash. NVMe lets such a disk borrow a little of the computer's memory for the table. Windows lends it some; we did not. Now it gets the 64 MB it wishes for at the start. Guoguang's upstream project does the same for disks on the Thunderbolt port.
- **What the disk can reach in the memory is still limited.** The SMMU lets it into this one piece more, and nobody else uses that piece. If the disk refuses, it works as before.
- A new switch, `debug.surface_disk_memory`: with 0 the disk does not use this memory, for comparisons. The journal has a new line, `disklent`.

**Results**

| Test | Before 27.3-0.10.14 | 27.3-0.10.15 |
| --- | ---: | ---: |
| Random reads of 4 KB, 1 program | 45 MB/s | **93 MB/s** |
| Random reads of 4 KB, 16 programs | 370 MB/s | **987 MB/s** |
| Random reads of 4 KB, 32 programs | 420 MB/s | **1200 MB/s** |
| Random writes of 4 KB, 16 programs | 136 MB/s | **232 MB/s** |
| Read in order, 4 programs | 6570 MB/s | **6950 MB/s** |
| Read in order, 1 program | 5070 MB/s | **5440 MB/s** |
| Written in order, 1 program | 3650 MB/s | **3990 MB/s** |

- [measured] The table is the average of three runs of `diskspeed`. The left column was recorded earlier, and other things have changed since then, so not all of the difference comes from this version.
- [measured] Within one start, with only the switch changed: a read of 4 KB takes 43 µs instead of 106, and 32 threads get 290 000 a second instead of 116 000.
- [measured] 16 threads wrote 4 GB of numbered blocks in random order. After the cache was emptied all 816 000 of them were read back, and none was wrong. The check with 13 kinds of disk images passes.
- [measured] The memory check, animation, video, sound and the NPU are fine, nothing crashed, and no system file failed its check.
- [host] 65 groups of tests pass, with 11 new cases such as a disk that refuses, too little memory and a wrong address. The emulator's disk does not ask for memory, so this cannot be tried there.
- Not tried: whether the disk goes on using this memory after the machine has slept.

## 27.3-0.10.14 (2027-01-01)

- **A signed block is always read as a whole.** 27.3-0.10.13 checks a block of 16 KB when it comes into memory, but what is read at a page fault could begin at any page. So about a third of the blocks were read and unpacked a second time. Now the range grows to whole blocks. Patch `0030`.
- **A program that was unpacked still runs.** When something opens a compressed file for writing, the system turns it into an ordinary one. Now all of it is checked while it is unpacked. Before, such a program could have been refused when it was started again.
- The journal has a new line, `cpufeatures`, with what the processor says about itself. It has the first version of the matrix extension SME, and SVE2. macOS uses neither of them here so far.

**Results**

- [measured] 262 blocks had to be read a second time instead of 43446.
- [measured] The desktop is there 2.68 s after the kernel's start. It was 2.69 and 2.71 s with 27.3-0.10.13.
- [measured] A compressed program that was opened for writing is unpacked and still runs completely. A changed program is still ended where it was changed.
- [measured] The memory check, animation, video, sound and the NPU are fine, and nothing crashed.
- [host] 65 groups of tests pass. [emulator] The complete macOS starts up to the login window.

## 27.3-0.10.13 (2027-01-01)

- **Starting up is another 1.7 s faster: signatures are checked when something is used.** macOS signs its files in blocks of 16 KB, and this processor uses memory pages of 4 KB. So every signed file used to be read as a whole when its signature was added, compared, and a digest noted for every page. The system's shared libraries are 84 files with 7 GB. Every start waited until they had been read, and most of that was never used. Now a compressed file, as all of the system's are, is checked block by block at the moment a block comes into memory. A Mac does the same, page by page. Patch `0029`.
- **The rule is as strict as before:** a page can be used only after its 16 KB were found to be as signed. Pages that were in memory before the signature came are checked first. Files that are not compressed are still checked as a whole beforehand.
- A new set of read-only counters, `vm.cs_native4k_*`, shows how many blocks were checked and whether any was wrong. `vm.cs_native4k_on_use=0` brings the old way back.

**Results**

- [measured] The desktop is there 2.69 and 2.71 s after the kernel's start (two starts). It was 4.41 s with 27.3-0.10.12, and 6.2 s yesterday morning. launchd begins at 0.90 s instead of 3.29.
- [measured] One byte was changed in a signed, compressed program. The rest of it still runs, and the process is ended at once when it gets to that block. The same test on an M4 Pro gives the same result.
- [measured] After a restart Calculator opens in 428 ms the first time and TextEdit in 365. That is about the same as before or faster (492 and 390).
- [measured] The memory check, animation, video, sound and the NPU are fine, nothing crashed, and no block of a system file was wrong.
- [host] 65 groups of tests pass. [emulator] The complete macOS starts up to the login window in 88 s instead of 149.
- About a third of the blocks are read twice, because what is read at a page fault is not aligned to 16 KB. The next version changes that.
- The tests confirmed a difference that has been there for long: the start options have `amfi_get_out_of_my_way=1`, so an ordinary program that does not ask to be ended on an error still runs after it was changed. A Mac ends it. This version does not change that.

## 27.3-0.10.12 (2027-01-01)

- **Starting up is almost a second and a half faster.** While it starts, the kernel paints lines of text on the screen. Each character was painted three times: the cursor was taken away, the character painted, and the cursor put back. It went pixel by pixel into screen memory that is not cached, about 2 ms for a line, and whoever printed had to wait. Now there is no cursor, and eight pixels are written at once. The text is still there, so a photo of it can still help when something goes wrong. Patch `0028`.
- **Your display settings are no longer changed at every start.** Two background items left from the early port set "turn display off" to never at every start, and the screen saver to never at every login. Now the values chosen in System Settings stay. System sleep is still off by default.

**Results**

- [measured] The desktop is there 4.41 s after the kernel's start. It was 5.86 s with 27.3-0.10.11. The first driver starts at 0.44 s instead of 1.29, and the NPU is ready at 0.93 s instead of 1.9.
- [measured] The display was turned off and on five times in a row, without a problem.
- [measured] The memory check, animation, video, sound and the NPU are fine, and nothing crashed.
- [host] 65 groups of tests pass. [emulator] The complete macOS starts up to the login window.

## 27.3-0.10.11 (2027-01-01)

- **New threads are faster.** Since 27.3-0.10.8 new memory is prepared 16 KB at a time, and so were the stacks of threads, although most threads use only a page or two. Stacks are left out now (27.3-0.10.10).
- **Fewer atomic operations on the way into the kernel and out.** Each time, the system books the time that has passed to the thread, the program and the processor. Each of the three accounts has only one writer at a time, but they were written with atomic instructions and full barriers. Ordinary reads and writes do. Patch `0027`.

**Results**

- [measured] Making a thread and waiting for its end takes 9.7 µs. It was 11.2 with 27.3-0.10.9.
- [measured] A system call takes 109 ns. It was 122 with 27.3-0.10.9, and 140 with yesterday's 27.3-0.10.7. A mach call takes 230 ns and waking a thread 1.76 µs, faster as well.
- [measured] The desktop is there 5.86 s after the kernel's start. It was 6.2 s.
- [measured] All kinds of disks were tried for the first time: APFS (with and without case), HFS+, FAT32, exFAT, UDF, ISO, a sparse image and three kinds of compressed images. Each was made, written, mounted again and compared, and all were right.
- [measured] A folder shared over NFS on the machine itself: 200 MB read and written, and right. Only v3; the server in macOS does not know v4.
- [measured] The memory check, animation, video, sound and the NPU are fine, and nothing crashed.
- [host] 65 groups of tests pass. [emulator] The complete macOS starts up to the login window.
- One thing is now certain: pages of 4 KB do not slow down ordinary programs. This processor's address cache is large. Reaching 8192 pages in random order within 32 MB takes 1.3 ns each time, about the same as with 64 pages. So there is no need for larger pages.

## 27.3-0.10.9 (2027-01-01)

This version does one thing: the kernel gets faster. It is one piece of work from 27.3-0.10.7 to here.

- **The kernel is now compiled the way it is written.** XNU keeps many tiny functions in files of their own, such as "which thread am I" or "which core am I on", and counts on the linker to merge each into a single instruction. Apple builds its kernels that way. The upstream script that we use had that step switched off, to build faster. So each of these functions was really called, and each call signed and checked a pointer. The step is on now, and 4515 such calls became 775. This is why entering the kernel took twice as long as on an M4, which we could not explain before.
- Merging makes the kernel larger, too large for its place between the extensions. So code that nobody uses is taken out. The names that Apple's extensions and our drivers need are listed in `kernel/keep-symbols.exp` and always stay.
- **Other cores are disturbed less** (27.3-0.10.8). When the rights of a page changed, the kernel told all 12 cores and waited for their answers, about 0.5 µs each time. Three cases no longer need that: nothing really changed, a read-only page becomes writable, or the page is new. Taking away rights or memory still tells every core. Linux does the same on arm64. Patch `0024`.
- **New memory is prepared 16 KB at a time** (27.3-0.10.8). This processor knows pages of 4 KB and 64 KB. A Mac has 16 KB, and programs are written for that. The same program therefore enters the kernel more often here: opening the Calculator takes 21025 page faults, and 6688 of them only for a neighbour in the same 16 KB. The first write now prepares the whole block. Patch `0025`; `sudo sysctl vm.zero_fill_around=1` switches it off.
- Counters that only kernel developers look at are gone, such as the statistics kept at every lock and a list of refused calls (27.3-0.10.8). Patch `0026`.
- New: `debug.surface_refused` (27.3-0.10.7, off by default) notes which system calls the kernel refuses. macOS 27.3 is newer than the kernel source that Apple has published, and this finds where the two do not match. Nearly everything it found is refused on a real Mac as well; there was no new problem. Patch `0023`.
- New tool: `diagnostics/pages.c`. Many threads ask for, write, copy and give back memory at the same time. It checks that the contents are right and that a write protection holds on all cores at once.

**Results**

The middle one of seven runs each, on the same Surface, 27.3-0.10.7 against 27.3-0.10.9.

| Test | 27.3-0.10.7 | 27.3-0.10.9 | Change |
| --- | ---: | ---: | ---: |
| One system call | 140 ns | 122 ns | −13 % |
| One mach call | 291 ns | 247 ns | −15 % |
| Asking about a file | 2.87 µs | 2.55 µs | −11 % |
| Opening and closing a file | 5.27 µs | 4.65 µs | −12 % |
| Reading 16 KB from the cache | 670 ns | 586 ns | −13 % |
| Waking another thread and waiting for its answer | 2.30 µs | 1.83 µs | −20 % |
| Starting a small program and waiting for its end | 1.17 ms | 1.02 ms | −13 % |
| Using 256 MB of new memory, for each 16 KB | 3.70 µs | 2.60 µs | −30 % |

- [measured] The three patches of 27.3-0.10.8 made large new memory about a fifth faster. Nearly all the rest comes from this version's way of compiling.
- [measured] One thing got slower: a program that touches one byte in every 16 KB takes 2.4 µs instead of 0.9 µs, because the whole block is prepared. A Mac prepares the whole block too. In the recording of a real program, 92 % of the pages were used.
- [measured] `pages` ran for 20 seconds with 12 threads: 23,000 pieces of memory, 646 forks and 129,000 changes of rights, and nothing was wrong.
- [measured] 240 pictures of an animation were all right. Video, sound, NPU and Wi-Fi work as before, and nothing crashed.
- [host] 65 groups of tests pass, and the 156 extensions of the boot collection were checked. The kernel's file is 4 % smaller.
- [emulator] The complete macOS starts on the new kernel up to the login window.
- New memory is still much slower than on an M4 Pro (0.70 µs for 16 KB), mostly because pages of 4 KB are handled one by one (inferred). Making a thread did not get faster: its stack now gets more pages than it needs. The next version changes that.

## 27.3-0.10.6 (2027-01-01)

The first work on external displays, from 27.3-0.10.1 to this version. **There is no picture yet.** It is about ordinary USB-C docks and adapters, which pass DisplayPort through; Thunderbolt and USB4 docks are not part of it.

- **The display's model and modes can be read** (27.3-0.10.1): `sudo sysctl debug.surface_usb4=screen`, and `sysctl -n debug.surface_usb4` shows the answer. This uses only the narrow channel beside the picture's lanes, and everything is put back afterwards. The display's serial number goes to the system and is never written to the log.
- **The system sees a second display** (27.3-0.10.3). The display driver registers one more screen, which stays empty while nothing is plugged in. The loader sets 128 MB aside for its pictures below 4 GB, where macOS has no memory of its own. `surface-screens=0` leaves all this out.
- **The code for the picture's link is written**: the PHY, the clocks, the training, a second way through the display engine, and plugging, unplugging and changing the mode. Each step is noted on the disk first; if a start stopped at one, the next start skips it.
- **Corrected: talking to the display worked only now and then** (found in 27.3-0.10.4, corrected here). A setting that Linux uses for older chips is wrong for the X2.
- **Corrected: 27.3-0.10.2 crashed while starting.** The system sends a pointer to a screen with nothing plugged in, too, and the lock for it did not exist yet. The machine went back to the version before by itself.
- 27.3-0.10.4 and 0.10.5 were only for finding faults: the link can be made by hand, step by step, without a restart for every try.

**Results**

- [measured] It reads a 27-inch 4K display and the HDMI dock before it. That dock has only two lanes of 5.4 Gb/s for the picture: at most 4K at 30 Hz, or 1080p at 120 Hz.
- [measured] The picture's clock locks, but the display receives nothing on the lanes, at any speed. The cause is not known yet.
- [measured] With no display connected, the built-in screen, animation, video, sound and the NPU work as before.
- [host] All 65 test groups pass. On a model of the chip, 34 displays were connected and removed, 22 of them with a fault on purpose; USB 3 was put back every time.
- Tried in the upper USB-C port, not in the lower one.

## 27.3-0.10.0 (2027-01-01)

- **Corrected: location services could not be switched on.** With location on, `locationd` crashed within a second, again and again, so the switch in System Settings seemed to do nothing. The cause is in our kernel and has nothing to do with location: the dispatch library of macOS 27 is newer than the kernel source that Apple has published. It first tells the kernel who holds a queue, with a flag that the published source does not know. Our kernel took that for "wake this thread", so a thread that was still waiting went on before its turn, its place in the queue was no longer valid, and the program crashed or stood still.
- The kernel now accepts such a message and wakes nobody, as Apple's does. The patch is `0022-a-queue-s-holder-is-named-not-woken`.
- This was not only about location. Any program could run into it with three threads that wait for two small queues on a common one.
- New tool: `diagnostics/workloop.m`. It puts the same questions to the kernel from a program. Run on a Mac and on the Surface, it shows whether both kernels answer alike.

**Results**

- [measured] The same stress test always crashed 27.3-0.9.56 within seconds. Now it makes 1.96 million waits in 5 seconds without an error.
- [measured] `locationd` runs from the start without a crash. It gets a position from Wi-Fi, and the system confirmed its time zone with it.
- [host] Four kinds of request now have the same answers on a Mac (27.2.1) and on the Surface. One case that the library does not use still differs: for such a message alone, for a thread that does not wait, Apple's kernel gives an error and ours does not.
- [host] All 64 test groups pass. [emulator] A whole macOS starts on the new kernel up to the login window.
- Guoguang's upstream project has the same crash of `locationd`, and this patch should work there too (inferred, not tried on that machine).
- Nobody has looked yet in an app such as Maps whether the position is accurate.

## 27.3-0.9.56 (2027-01-01)

- **No more useless overflow checks in the kernel.** 27.3-0.8.1 had switched off only one half: what answers the checks was gone, but the compiler still put them in, in 436 of 985 files. Now there are none, as in a Mac's kernel. The kernel also builds from an empty folder again; until now it did only because of an old file.
- **Corrected: the USB4 and NPU drivers used too much stack.** A kernel thread has 16 KB of it. Three functions of the USB4 driver took 4208 bytes each and one of the NPU driver 1344, and the limit is 1280. Nothing has happened, but in a bad moment it could have crashed the machine.
- Every build now checks how much stack all drivers use, and stops if it is too much.

**Results**

- [host] The kernel builds from an empty folder in 2 minutes 34 seconds; none of its 974 files has the checks, and it is 138 KB smaller. All 64 test groups pass.
- [host] The USB4 driver takes at most 880 bytes of stack and the NPU driver 1136; every driver is below its limit.
- [emulator] A whole macOS started on the new kernel and ran for 200 seconds without a crash. It was ended by hand then, before the desktop.
- [measured] On the Surface it starts as before, and animation, video, sound and the NPU work.
- [measured] The kernel's everyday work is 1 to 2 % faster, new memory 5 %, and opening and closing a file 0.7 % slower; medians of seven runs each. That is little, and close to the error of the measurement.
- [measured] The main results were taken again, and the tables of the README are the new ones. The internal SSD reads 6.6 GB/s and writes 5.6 GB/s (average of three runs); dragging a window averages 119.6 FPS with 103 FPS in the slowest 1% (the middle one of three runs, all of tier A); making a thread takes 12.3 µs, and a pipe and back 4.2 µs.
- The changed USB4 code was not tried with a disk case yet.

## 27.3-0.9.55 (2027-01-01)

- **Corrected: sometimes the NPU did not start.** The GPU, the sound and the NPU all send a message to the always-on processor 1.6 seconds after the start, and there is one box for it. When two met, the second was refused, and that start went without the NPU; the same could have happened to the sound. The drivers take turns now.
- They also take turns when they ask for shared memory. The hardware's lock for it keeps other processors out, but not two of our own drivers.

**Results**

- [measured] In nine starts in a row the NPU, the neural engine and the sound were there every time, the NPU after about 1.9 seconds. With 0.9.54 one start in six went without the NPU.
- [measured] Seven of them were restarted 15 seconds after the start; each time the system was back after 22 to 24 seconds, and nothing crashed.
- [host] All 64 test groups pass.

## 27.3-0.9.54 (2027-01-01)

- **The NPU starts with the system, and no longer 90 seconds later.** The delay was there because upstream's Yoga restarted by itself when its NPU was started right after the desktop. If something goes wrong within a minute of the NPU's start, the next start still leaves it off by itself.
- **Corrected: a restart or shutdown right after the start took very long.** Asked for within 90 seconds of the start, it stood still until those 90 seconds were over, and looked as if the machine hung. The NPU service waited for the NPU and did not look whether it had been told to end. Now it ends when it is told. This has been so since 27.3-0.5.0.
- **Corrected: a restart in good order was taken for a failure.** The NPU's start counts as good after a minute. After a normal restart before that, the next start took the last one for a broken one and did without the neural engine. A normal shutdown is noted as one now.

**Results**

- [measured] The NPU is ready 1.9 seconds after the start, and text was recognised at 22 seconds. Each time takes 0.41 to 0.49 s, as before.
- [measured] A restart 15 seconds after a start takes 23 seconds; it was 92 before the correction. The neural engine is there afterwards.
- [measured] In six starts the machine never restarted by itself; four of them ran for more than 70 seconds. In one of the six the NPU did not start; see 27.3-0.9.55.

## 27.3-0.9.53 (2027-01-01)

- **Corrected: after some starts a Thunderbolt disk did not come up by itself.** The part that looks at the plugs and the part that brings up disks use the same note on the disk. The second sometimes read it before the first had finished, took that for a start that had stopped there, and did nothing until the next one. It waits for the first now.
- **Corrected: ejecting a Thunderbolt disk said that it had failed.** The volumes were unmounted and everything was written, but the driver answered "not supported" to the eject at the end. It says yes now, as with Apple's external NVMe disks.

**Results**

- [measured] With 0.9.52 three of five starts were misjudged and went without the automatic part; from 0.9.53 on, 19 starts in a row were right.
- [host] All 64 test groups pass. The eject was not tried on the Surface with a real disk yet.

## 27.3-0.9.52 (2027-01-01)

Why the Thunderbolt 3 case did not go into Thunderbolt is known now, and three things that came after it are corrected.

- **It was the power.** The firmware gives both USB-C ports together 22.5 W for what is plugged in. The first one gets 15 W, and 7.5 W are left for the second. This Ugreen case wants 15 W; without them it refuses to say which modes it knows, and the firmware takes it for USB 3. With the adapter in the other port unplugged it went into Thunderbolt at once. **Plug the disk in first, and the rest after it.** `plug` now marks a port that got too little with `short=1`.
- **Corrected.** 0.9.50 said that asking as an "installer" forbids Thunderbolt, and 0.9.51 that the firmware was the reason. Neither is true: the case was short of power every time.
- **A Thunderbolt 3 device has to be told by which of its adapters it is reached.** It says 0 itself, and the number is only in the address of its answers. Upstream's device is a USB4 one and says it, so upstream has no such step, and with this case the driver stopped at "ask the device". It is written down for the device now, as Linux does.
- **The second lane and the buffers of a Thunderbolt 3 device** follow Linux's rules too: lanes go in pairs, 1 and 2 or 3 and 4, and one path gets 32 buffers, or 16 if the lanes are not joined.
- **No more pretending to go back to USB 3.** The firmware hears only once after a start whether the system takes tunnels and ignores every later word, so after a reset of the connector it went into Thunderbolt again. Now there are three tries, with a reset of the connector before the last one. If they fail, or if there is no disk behind the device, it is left alone until it is unplugged. **A dock that knows Thunderbolt or USB4 therefore does not work for now**; `surface-cable=0` in the boot arguments turns all of this off.
- **`open`**, for root only: what does not come up stays as it is for 15 minutes, its registers can be read and written one by one, and then it is tried again.

**Results**

- [measured] The Ugreen Thunderbolt 3 case comes up at 40 Gb/s, and the KLEVV 4 TB disk in it is there by itself. In the upper port one reader gets 2553 MB/s, four together 3041 MB/s, and writing 2576 MB/s; in the lower port 2491, 3042 and 2376 MB/s. By USB 3, reading was 585 and 1020 MB/s.
- [measured] 144 files have the sums that they have on the Mac. 4 GiB in large files and 2000 small ones were written and came back the same after the disk was taken anew; the check of the file system finds nothing. No crash, and everything else works as before.
- [measured] Unplugged from one port and plugged into the other while the system runs, it comes up by itself (nothing was being read or written at that moment).
- [measured] At the first start after the installation it did not come up by itself; see 27.3-0.9.53.
- [host] The model of the link now behaves like the real case, and the old code fails on it as it did on the machine. 76 links, 64 failures and 48 refusals pass, and all fourteen faults put in on purpose were caught. All 64 test groups pass.

**Not known**

- A real USB4 case, and a cable pulled during a transfer, were not tried yet.

## 27.3-0.9.51 (2027-01-01)

Ways to see why the firmware does not let a Thunderbolt 3 device into Thunderbolt. They do nothing by themselves and are for root only.

- `log` reads the diary of the processor that looks after the plugs (SOCCP); `sysctl -n debug.surface_usb4_log` shows it.
- `ucsi N` asks it one question and shows the answer. Only questions and a new agreement are let through, never a firmware update or a change of who gives power.
- `pan N` changes for the time being what it is asked for.

**Results**

- [measured] With 0.9.50, which asks as Windows does, the Ugreen Thunderbolt 3 case still gets only USB 3, so the code for the link has not had a chance to run. By USB 3 it works.

## 27.3-0.9.50 (2027-01-01)

USB4 and Thunderbolt 3 disks work when they are plugged in. The link comes up by itself, and the disk is there like any external one. This entry includes 27.3-0.9.49.

- **By itself.** Only when the system starts from the internal disk. Every step is on the disk before it is taken, and after a start that stopped here the next one leaves it alone. `surface-cable=0` in the boot arguments turns it off.
- **Reading and writing.** Before the system gets the disk, its first 32 MiB are read twice and compared; if they differ, the system does not get it. The whole disk can be read and written, with any partition table or none. `ro` and `rw` switch between read only and writable.
- **A pulled cable ends well.** Every request that is under way returns an error, the disk leaves the system, the port goes back to USB 3, and the next plug works again. The PCIe controller now returns ones when nobody answers, and does not pass an error to the processor.
- **Devices without a disk go back to USB 3.** For a dock, or for whatever does not come up in three tries, the driver has the firmware keep USB4 away and resets the connector, so the device works by USB 3 as before. That ends when it is unplugged.
- **Corrected: the firmware kept Thunderbolt away.** 0.9.48 asked the firmware as an "installer", and that value forbids USB4 and Thunderbolt. It has to be "an installed system", as Windows says. The bytes for direction and use also carry the number of the message's form, which is taken off now.

**Results**

- [measured] With 0.9.48 a Ugreen Thunderbolt 3 case (Intel JHL7440) got only USB 3 from the firmware. By USB 3 it works: 585 MB/s for one reader, 1020 MB/s for four.
- [host] 24 plugs with four threads reading and writing at once: every request had exactly one answer, and the contents were right.
- [host] The NVMe model passes 260 rounds, the PCIe model 16 disks and 142 ways to fail.

## 27.3-0.9.48 (2027-01-01)

The first try to bring up the link to a real USB4 or Thunderbolt 3 device and to read the disk behind it. This entry includes 27.3-0.9.47. It does nothing by itself and runs only when root writes `link` or `tunnel`.

- **The link (`link`).** Once a USB4 or Thunderbolt 3 device is plugged in, the driver starts that port's router, tells its microcontroller, waits for both lanes, joins them into one, and reads what the device at the other end is. After 20 seconds it disconnects and gives the port back to USB 3.
- **To the disk (`tunnel`).** With the link up it makes a PCIe tunnel, starts the router's own PCIe port, finds the NVMe disk behind the bridges, reads its model and the types of its partitions, measures how fast it reads, and compares the same part read twice.
- **No list of brands.** How many bridges there are and which branch the disk is on, the driver finds out by itself.
- **Read only.** Commands that write are stopped at the one place that all commands pass, even if the disk's table looks like that of the internal one. The system does not see the disk either.
- **Its own buffer and nothing else.** Like the internal disk, a disk behind the tunnel has a memory table of its own and cannot reach any other memory.
- **The NVMe part takes disks of more than 2 TiB.** The number of sectors had only 32 bits, and a 4 TB disk was refused.
- **Different from upstream.** Upstream takes every version byte that is not 0 for USB4, but Intel's Thunderbolt 3 chip JHL7440 says 16. Used as it is, that would have written wrong things into its registers. As in Linux, only 32 and above count as USB4 now. The PCIe port is started in the order of the Linux driver for this chip; its clocks and addresses are not those of the X1E.

**Results**

- [measured] On the Surface everything else works as before. The internal disk reads 3.3 GB/s, and 1 GiB written came back the same twice. No Thunderbolt or USB4 device has been plugged in yet.
- [host] The link: Thunderbolt 3 and USB4 devices, both ports, both ways round, with 64 links, 64 failures and 48 refusals, and the port given back every time.
- [host] PCIe: the disk was found in four kinds of cases and docks, 142 ways to fail all ended cleanly, and nothing at the other end is touched once the cable has gone, at any moment of the search.
- [host] NVMe: 256 rounds pass, 12 of them with a 4 TB disk behind a tunnel. The 244 rounds of the internal disk are as before.
- [host] Nineteen faults put into the code on purpose were all caught. All 64 test groups pass.

**Not known**

- Whether the link comes up on the machine. I found no record of anybody using a Thunderbolt 3 device with this chip.
- What happens when the cable is pulled while the disk is being read. The driver looks at the link before every access, but a very short gap remains in which the machine may restart.

## 27.3-0.9.46 (2027-01-01)

USB 3 works whichever way round the USB-C plug is. This entry includes 27.3-0.9.45.

- **The driver follows the plug.** A USB-C plug has two sets of fast lines, one for each way round. Until now we always used the set that the firmware had left, so a plug that was turned over had only USB 2. Now the driver asks the processor that looks after the plugs (the SOCCP) which way round it is and switches the PHY to that set, as Linux does.
- **It happens by itself after the start**, only when the system comes from the internal disk. The boot argument `surface-plugs=0` switches it off. If the last start stopped at this step, it is left out this time.
- **Devices that were plugged in before the start are now seen.** The first question about them was always answered with "nothing is plugged in".

**Results**

- [measured] Before, a T5 on the same cable had 480 Mb/s when the plug was turned over. Now it has 10 Gb/s in both ports and both ways round. Each switch takes about 5 ms.
- [measured] Reading from the T5: 420 to 447 MB/s with one program and 565 MB/s with four at once, which is the T5's own limit.
- [measured] Slept and woke three times with both ports empty.
- [host] 64 groups of tests pass.

**Not known**

- With a USB-C to USB-A cable, the T5 in the lower port had transfer errors and resets under heavy reading; the upper port had none. With a USB-C cable plugged in directly, the lower port had none either. The cause is not known yet. For disks, a direct USB-C cable is the better choice.
- Whether a device that was plugged in the other way round before the start gets the fast lines. Plugging it in again always works.
- Writing speed has not been measured.

## 27.3-0.9.44 (2027-01-01)

The lower USB-C port works. This entry includes 27.3-0.9.43.

- **Devices could not be read.** After a device has its address macOS suspends the port. On this machine nothing resumes it, and every request after that timed out. The upper port has long been protected: while a device is plugged in, the port may not be suspended. The lower one was made for the startup disk alone and had no such protection. Now both ports treat every device alike.
- **With something plugged in at the start, the lower port did not start at all.** The firmware leaves the controller stopped with an error. The upper port resets it first, and now the lower one does as well.
- When the system starts from an external disk, the lower port still serves only that disk.

**Results**

- [measured] Before, an adapter in the lower port left it suspended, and it was reset about every 8 seconds. Now the adapter and a keyboard behind it work, and the port stays active.
- [measured] Plugged in at the start, unplugged and plugged in again, and moved to the other port: all work.
- [measured] Slept and woke three times with the devices in the lower port, and they were still there.
- [host] 64 groups of tests pass.

**Not known**

- Fast USB 3 devices in either port, when the system starts from the internal disk.
- How much more is drawn while a device is plugged in, now that its port does not rest. Without a device nothing changes.

## 27.3-0.9.42 (2027-01-01)

The Surface has slept and woken for the first time. The NPU no longer runs at full speed for nothing. This entry includes 27.3-0.9.37 to 0.9.41.

**Sleep (off by itself, still on trial)**

- **How:** the memory keeps its power and all processors stand still, but for one that looks every 50 ms whether to wake (suspend-to-idle). It is built on Guoguang's and yzddmr6's work, changed for our kernel at EL2.
- **The step that matters had never been taken.** Our compiler made the kernel believe that no driver cares when a change of power is done, so the system went through all of falling asleep and the processors did not stop. Upstream's EL2 branch has the same correction.
- **The power button:** a short press sends the lit machine to sleep and wakes it again. macOS by itself takes the button only for the display. Holding it still switches the machine off.
- **A finger lights the dark display.** macOS took no notice of it before.
- **If it does not wake, it restarts by itself.** Another processor keeps watch and has the firmware restart the machine after 15 seconds without a sign. If the power chip does not answer for two seconds, the machine wakes at once.
- To switch it on: `sudo sysctl debug.x1e_sleep_enable=1`, until the next start. `sysctl machdep.x1e_sleep` tells what came of it.

**The display going dark**

- **It used to stop the kernel.** Painting the picture black used an instruction that this kind of memory does not allow. The code had never run on the machine.
- **The graphics driver stays through a sleep.** It took the system's "no power" for the end and left for good, and the desktop woke without a GPU. Now it leaves only when the system shuts down.
- **The picture stays smooth after the display comes back.** Once, with 27.3-0.9.41, the display hardware missed the bit for "the colours have changed", and the processor had to carry the pictures from then on: scrolling was no longer smooth. The step for exactly this has been there since 27.3-0.9.16, but it checked too early and gave up every time. Now it runs.
- **There is no limit to how often the display may go dark.** After 20 times the fast way to the display used to stay off until the next start.

**Power**

- **The NPU lets go when it is done.** The program on it asks for the highest clock, 25 GB/s of memory and all of its units as soon as it is opened, and the system's service has it open from the start. So the NPU never slept again from about 105 seconds after the start. Now it gives everything back after 10 seconds without work and takes it again for the next calculation.
- **Parts that the firmware leaves on for nobody are switched off:** a third USB controller with its two PHYs, the UFS controller, the SD card's clocks and the PHY of a third USB-C port. Linux switches unused parts off as well.

**Results**

- [measured] 27.3-0.9.41 slept and woke ten times in a row, 8 seconds each, without a failure: the network was back after about 1 second, and the picture, the GPU, a USB keyboard and its adapter were all there. No crash reports.
- [measured] With 27.3-0.9.42 the display went dark and came back 25 times, the fast way was there again every time, and of 240 pictures after that none was late. The missed bit did not appear again, so that correction is proven only in the tests.
- [measured] The power button wakes it (once each with 27.3-0.9.39 and 0.9.40). A USB keyboard plugged in during sleep works afterwards.
- [measured] The NPU's processor falls asleep about 10 seconds after the last calculation and stays asleep. After that `npu-check` passes, and it is as fast as before: 1.46 ms for a 1024×1024 matrix product.
- [measured] All three groups of unused parts go off at the start, and the machine runs as before.
- [measured] With the rest of the Wi-Fi link on, four minutes of download ran at 695 Mbit/s, with a longest standstill of 81 ms. Linux reports stalled downloads on this model; they did not appear here.
- [emulator] The whole system slept and woke twice and shut down in order. With the first processor made to stand still, the machine restarted by itself after 18 seconds.
- [host] 64 groups of tests pass.

**Not known**

- How much it draws asleep, and whether it lasts a night. The GPU, the disk and USB still have power then.
- What happens when the battery runs out in sleep: nothing wakes the machine for that yet.
- How many watts the NPU and the unused parts save. There has been no chance to measure it.

## 27.3-0.9.36 (2026-12-31)

Idle, the machine draws a third less, and the fan stops. "Battery" in System Settings begins to have a history. This entry includes 27.3-0.9.31 to 0.9.35.

- **The link to the internal SSD rests now, and that is the largest part.** The PCI Express link between the processor and the disk stood ready at full speed even with nothing to carry. The firmware had set up its deep rest at both ends; only the last switch was off (ASPM L1).
- **Three supplies go down when nobody needs them.** The NPU and the video unit each asked for the highest level of CX, MXC and MMCX and never let go. Now all wishes are kept in one place and the highest counts; otherwise it is the "nominal" level that the rest of the chip needs. A film or work on the NPU raises them as before.
- **The link to the Wi-Fi card rests as well.**
- **On the battery the Wi-Fi radio sleeps between packets, and the disk goes to a low power state by itself.** For the radio macOS says when; until now we ignored it. On the charger neither changes, because both make the first answer after a pause a little slower. (Correction: the radio's half never worked, the command did not reach the card; see 1.1.6.)
- **The battery page.** The system image had macOS's record of power use switched off, so "Battery" had no history. It is on now, Guoguang's way. It takes some use until there is a curve.
- Each has a switch for root: `debug.surface_disk_link`, `surface_disk_rest`, `surface_wifi_link`, `surface_wifi_rest`.

**Results**

- [measured] With the display on and nothing going on, the whole machine draws 4.7 W instead of about 6.9, by the battery's gauge and at the same brightness.
- [measured] Switching the rest of the disk's link off and on again made a difference of about 1.8 W, twice. The supplies are about 0.3 W. The Wi-Fi link and the two things on the battery have not been measured by themselves.
- [measured] About 8 minutes after the start the fan went from 3000 turns a minute to 0, and stayed there for the 6 minutes that were watched. Before, it never stopped when idle.
- [measured] Reading from the disk without a pause is as fast as before. The first small read after a pause of 0.15 seconds takes 1.0 ms instead of 0.5. With the disk itself at rest it is 4 ms, and up to about 30 after more than 2 seconds, so that is for the battery only.
- [measured] Wi-Fi is as fast as before, about 590 and 540 Mbit/s for the two directions.
- [host] 64 groups of tests pass.

**Not known**

- How much is saved while a film plays.
- How long the battery really lasts. From 4.7 W it would be about 11 hours idle with the display on.

## 27.3-0.9.30 (2026-12-31)

USB4 has run on the Surface for the first time: the routers of both USB-C ports start, and what is plugged in can be asked for. This entry includes 27.3-0.9.28 and 0.9.29.

- **The USB4 routers.** The new driver does nothing by itself and works only when root asks: it gives a router power, loads the Surface's own firmware, starts it, reads its configuration, and gives the USB-C port back to USB 3.
- **What is plugged in.** On this chip another processor (the SOCCP) knows that. The driver can talk to it: how many ports there are, whether something is in them, and whether a plug is used for USB 3, a display or USB4.
- **USB4 devices do not work yet.** Next the link has to come up, and that takes a USB4 device, or a Mac and a Thunderbolt cable.
- How to use it, and more: [usb4.md](usb4.md).

**Results**

- [measured] Both routers are up after 65 to 70 ms and report PCIe, USB 3 and two DisplayPort adapters. 2010 questions after each start had no wrong and no late answer.
- [measured] Both USB controllers go on running after the stop.
- [measured] The SOCCP reports two USB-C ports, both empty, and has accepted that it tells of plugs by itself.
- [host] 64 groups of tests pass.

## 27.3-0.9.27 (2026-12-31)

The kernel runs with SSBS on, and its everyday work takes 6 to 28 % less time.

- **The kernel may load ahead of a store too.** While an earlier store is not finished, the processor may already read what comes after it, and repeats that if it was wrong. Programs have run like this since 27.3-0.7.0, the kernel did not.
- **The price:** one layer of protection against Spectre v4 inside the kernel. [upstream docs] XNU has it like this on Apple's chips, Linux leaves it off by default. The owner of the machine decided it.
- The drivers' own threads have it as well. They never take the path that switches it on by itself.

**Results**

[measured] Medians of 5 runs each, in nanoseconds:

| Job | 27.3-0.9.26 | 27.3-0.9.27 | Change |
| --- | --- | --- | --- |
| System call | 149 | 140 | −6 % |
| Mach call | 334 | 295 | −12 % |
| Look up a file (stat) | 3376 | 2887 | −14 % |
| Open and close a file | 6018 | 5251 | −13 % |
| Read 16 KB from the cache | 814 | 675 | −17 % |
| 16 KB of new memory | 1000 | 722 | −28 % |
| Two threads, there and back, pipe | 3016 | 2650 | −12 % |
| Two threads, there and back, condition variable | 2529 | 2312 | −9 % |
| New thread | 12011 | 11231 | −6 % |
| Start a new program | 1334057 | 1122320 | −16 % |

- [host] 63 groups of tests pass, and the whole system starts and restarts in the emulator.

**Tried and not taken**

- The system calls the internal disk a disk image. [host] Reported as a disk on PCI Express in the emulator, APFS wants the hash of the system volume that iBoot hands over; there is none, and the machine restarts. So it stays as it is, and only the name on the screen is affected.

## 27.3-0.9.26 (2026-12-31)

USB works again: from 27.3-0.8.1 to 0.9.24 neither of the two ports started. "About This Mac" shows 16 GB of memory. This entry includes 27.3-0.9.25.

- **The USB ports can be used again.** 27.3-0.8.1 gave macOS 12.9 GB of memory instead of 12, but two places in the USB driver still asked for exactly 12. If that did not fit they did not start, and said so nowhere. A keyboard, a mouse or a disk did nothing during that time, while the README went on saying that USB works. That was our oversight.
- **A port that was empty at the start can be used later.** When the system started from the internal disk, one of the ports only came up if the startup disk was in it. That dates from 27.3-0.1.6, which changed two of three checks.
- **So that it cannot break unnoticed again:** the test now takes the size of memory from the installer itself, and no driver may ask for a fixed size any more; the USB driver says in the system's log why it does not start; and the look at every new version counts the USB controllers that run.
- **"About This Mac" shows 16 GB.** A real Mac reports how much memory is installed, and separately how much of it can be used. We reported 12.9 GB for both. There is no more usable memory than before, and the limit for memory that programs may lock still goes by the 12.9 GB.

**Results**

- [measured] Started from the internal disk with both ports empty, both USB controllers run; with 27.3-0.9.24 neither did.
- [measured] The system reports 16 GB installed and 12.9 GB usable, and programs may lock 9.4 GB at most.
- [host] 63 groups of tests pass, and the whole system starts and restarts in the emulator.

**Not known**

- No real USB device has been plugged in since the repair.
- [inferred] Starting from an external USB disk must have failed with 27.3-0.8.1 to 0.9.24 too, for the same reason. That was not tried, neither then nor now.

## 27.3-0.9.24 (2026-12-31)

The touch driver is woken as soon as the panel has something, and no longer looks at fixed times.

- **The pin by which the panel says that it has data is an interrupt now.** The driver used to look at that pin from time to time: every 2 ms while a finger was on the panel, every 8 for a while after, and every 16 when it had not been touched for ten seconds. So the first touch was noticed latest. Now the pin wakes the driver when it changes.
- **The rules are those of Bluetooth:** the interrupt has to come 50 times before it is relied on, the driver still looks every 250 ms after that, and it goes back to fixed times if the interrupt turns out to be unreliable. The code for sleeping and waking has moved from Bluetooth to `platform/LineWake.h` and `platform/WakeLine.h`, and both use it.
- If the pin keeps saying that there is data, and three reads in a row bring none, the driver goes back to fixed times as well, so that it does not read without end.

**Results**

- [host] With a model of the panel: a touch report waits 5 microseconds instead of 1.05 ms on average and 9.3 ms at most. With nobody touching it there are four looks a second. In both bad cases, an interrupt that never comes and a pin that is never let go, touch works as it did with fixed times. 62 groups of tests pass.
- [measured] The interrupt is connected, none came without a reason, and everything else works as before.

**Not known**

- **No real finger has been tried yet.** Nobody touched the panel during the trial, so the driver is still checking the interrupt and looks at fixed times as before. It relies on the interrupt after about half a second of touching. In the journal `touchwake phase=2` means that it does, and `missed=` is how many were lost.

## 27.3-0.9.23 (2026-12-31)

The Bluetooth driver is woken when data comes, and no longer goes to look for it.

- **The serial line of the Bluetooth controller uses its interrupt.** The driver used to look every millisecond, and since 27.3-0.9.20 every 5 to 10 while it was quiet; what came in between had to wait. Now it wakes at once when something has come, or when the system has something to send.
- **It is checked before it is relied on.** The interrupt has to come 50 times first, and after that the driver still looks every 250 ms. If too many are lost it goes back to looking at fixed times. An interrupt only wakes, and cannot come again before the driver has run, so one that comes without a reason cannot hold up a processor.
- The rule for checking an interrupt was Wi-Fi's alone. It is now `platform/LineTrust.h`, and both use it.

**Results**

- [measured] In use from the first start: 2521 interrupts in 9 minutes, none lost, and no errors on the line.
- [measured] With nobody at the machine our own drivers wake the processors 899 times a second instead of 1120. The temperature of the body and the fan are unchanged.
- [host] Five cases on a model of the serial line: an interrupt that works, one that never comes, one that gets lost, one that keeps coming without a reason, and data that nobody has taken away yet. In the good case nothing waits longer than 0.2 ms, in the worst as long as with looking at fixed times. 62 groups of tests pass.

**Not known**

- No device has been paired, so how a mouse, a keyboard or headphones feel has not been tried. What was measured are the announcements of devices nearby.

## 27.3-0.9.22 (2026-12-31)

Reading the time is faster, and it is known now why a call into the kernel takes twice as long as on a Mac. This entry includes 27.3-0.9.21, which was only for measuring.

- **The time is read with the processor's own single instruction** (FEAT_ECV). Until now the kernel, and `mach_absolute_time()` in every program, stopped for a moment before each read. XNU knows the newer instruction but uses it only when it is built for Armv8.6; now the processor is asked whether it has it.

**Results**

- [measured] `mach_absolute_time()` takes 23.4 ns instead of 27.5 (5.5 on an M4 Pro). An exact read of the counter alone takes this chip about 21 ns, so little more can be gained.
- [measured] From one thread to another and back: 2966 ns instead of 3204 through a pipe, 2516 instead of 2667 with a condition variable. A new thread takes 11.3 us instead of 12.0. Other everyday work is about as fast as before.
- [host] 62 groups of tests pass, and the whole system starts and restarts in the emulator.

**Why a call into the kernel is slow**

- [measured] Going into the kernel and back alone takes about 600 cycles, against 241 on an M4 Pro. No single instruction on the way is expensive; it is the kernel's ordinary code that is slow.
- [measured] The kernel runs with SSBS off: nothing may be read ahead of a write that has not finished. With it on for a moment, in the measuring code alone, allocating and freeing memory took 43.7 ns instead of 57.2, looking up a path 158 instead of 183, a lock and unlock 9.0 instead of 11.1, and finding a process by its number 20.8 instead of 27.9.
- **It has not been switched on.** Being off is a protection against Spectre v4. [upstream docs] XNU has it on by default on Apple's chips, and Linux has it off in the kernel by default. Programs have run with it on since 27.3-0.7.0.
- The kernel's heavier self-checks were never compiled in, so a release configuration would bring little. Its atomic operations already use the newer single instructions.

## 27.3-0.9.20 (2026-12-31)

Our drivers no longer keep waking the processors of a machine that nobody touches. It began with a fan that would not stop on an idle Surface. This entry includes 27.3-0.9.17 to 0.9.20.

- **Every program that uses the GPU looked every millisecond, also with nothing on the GPU at all.** In each start the GPU's interrupt is listened to first and used only after 200 jobs; until then each program's waiting thread looked by itself. A machine that nobody touches has two or three jobs a minute, so that went on for ten to twenty minutes, and WindowServer and four other programs woke the processors about 6000 times a second between them. Now nobody looks while the GPU is idle, and a version that has proven its interrupt before uses it after 5 jobs.
- **Fewer looks when there is nothing to do:** Bluetooth's serial line every 5 ms instead of every one once it has been quiet for 20 ms, and every 10 after three seconds; the GPU's driver every 20 ms instead of 4 while the GPU is idle; the NPU's every 100 instead of 10 after two seconds without a calculation; the touch panel every 16 instead of 8 when it has not been touched for ten seconds; USB every 20 instead of 1 with nothing plugged in. As soon as something happens they are as quick as before.
- **A processor chooses its rest by how long it will probably wait.** Since 27.3-0.9.7 processors always wait by themselves. That made threads four times as fast, but a core with nothing to do for long never got a deeper rest. Now it is as in Linux: only when the last wait took more than a millisecond, and the next timer is as far away, does the firmware put that one core to sleep (PSCI state 4). The state for a whole cluster is not used; Linux took it out because machines froze.
- **The display's way back covers one more case:** if only the bit for the colour matrix is never taken by the panel, it is asked for once more, and then the pictures go on without waiting for it. This would explain everything seen in the fault of 0.9.15, but it is only inferred.
- **The kernel answers one more question** (operation 10 of `persona(2)`). The system's library in macOS 27 asks it. The answer used to be "function not implemented", and is now the same as a Mac's, case by case.

**Results**

- [measured] About ten minutes after the start and with nobody at the machine, all cores together went to rest about 6500 times a second before and 1270 times now, 830 of them into the deeper rest of a single core. WindowServer went from 1569 times a second to a few, our own drivers from about 1750 to 1120.
- [measured] A new thread takes 12.0 us instead of 13.9, and other everyday work is as fast as before. If the firmware is asked for every wait, a new thread takes 40.6 us, which is why that is not done.
- [measured] **The fan still does not stop on an idle machine.** 46 journals show that the machine's own controller (SAM) goes by the temperature of the body: each time the fan stopped, sensor 12 was between 38.9 and 39.3 °C. Idle it now stays between 40 and 42 °C, so the fan keeps turning at its lowest speed, about 3000 turns a minute. With 80 % fewer wakeups the temperature hardly changed, so most of the heat comes from elsewhere.
- [host] A waiting thread is woken by the next job, run many times together with upstream's kernel tests. 62 groups of tests pass, and the whole system starts and restarts in the emulator.

**Not known**

- That the fan no longer stopped after 27.3-0.9.7 fits the change of 0.9.7 only in time. With the old way of resting, in the same start, the processors were less than 1 °C cooler. The machine had been working for many hours on the day of the measurement, and the temperature of the room was not noted.

## 27.3-0.9.16 (2026-12-31)

A swipe up from the lower edge brings the Dock every time, pictures are made at the panel's true rate, and a display fault that made the fan race is cured. This entry includes 27.3-0.9.12 to 0.9.15.

- **When the Dock hides, a swipe from the lower edge brings it.** The gesture is macOS 27's own, but it is particular: the finger has to come down about 4 to 25 points above the edge, must not be faster than about 1300 points a second at first, and has to be up again within about half a second. A real finger that comes in over the frame is often too fast, too slow, or already too high when it is first seen, so it worked only now and then. The touch driver now only finds out whether a finger comes in over the lower edge, and hands the system a standard swipe for it. Fast, slow, aslant or with the picture turned, it is the same.
  - Taps in the lowest 5 mm work as before, but the system hears of them when the finger is lifted, or after a quarter of a second.
  - If the Dock is always visible, a swipe up that begins in the lowest 5 mm becomes that short standard swipe as well, and cannot be used for a long scroll.
- **The system knows the panel's true rate.** The panel runs at 119.73 Hz and we had always said 120. The system made 0.27 pictures a second too many, so about every 3.7 s one was made for nothing, and the moment of drawing kept drifting against the panel. The place changed in 0.9.12 is one the system does not use; it took effect when 0.9.13 put the true value into the display mode.
- **The display finds its way back from the slow path.** In one start of 0.9.15 a flip failed after 7 seconds. After that the driver found the display's registers different from the start at every look, and gave up after five. So until the next start the processor copied every picture, WindowServer took 70 % of a core, and the fan turned fast because of it. The driver now keeps what those registers were at first, writes them back when it finds them different, and looks again. If that does not help, it tries again every 10 seconds. The journal says what was different.

**Results**

- [measured] A real finger, several swipes in a row: the driver recognised 8, and the system's log has the Dock coming 8 times.
- [measured] With a finger simulated by the driver, the standard swipe brought the Dock at all 13 places and speeds tried along the edge. Fingers handed to the system as they were gave the same result every time: of the swipes repeated six times, those that work worked six times and those that do not failed six times.
- [measured] The beat that programs get from the system went from 8.333 ms to 8.352, the same as the panel's. The panel's flips no longer move against it (the drift in 5 s went from about 3 ms to nothing measurable).
- [measured] Dragging a window twice: 119.5 and 119.7 FPS, 1% low 94.0 and 114.4, and 8.8 ms for the longest frame of the second run, the best so far. The window is moved halfway between two refreshes here (`SURFACE_DRAG_SYNC=link`). With the old 120 Hz timer the same display code gives 118.1 FPS, because the timer and the panel do not have the same beat.
- [host] Touch: four orientations, five speeds, swipes aslant, and 3000 rounds of random fingers. Display: every register that we write was spoiled in turn, and each one came back. 61 groups of tests pass; one of them could fail wrongly on a busy Mac and has been corrected.

**Corrections**

- From 27.3-0.7.0 to 0.9.13 the window-dragging figures "with nothing else running" were not that. A mistake in our test script started two programs beside it that kept two cores busy. The figures of that time are too low, and the fan ran faster for it. Earlier versions are not affected.
- 27.3-0.9.11 asked why runs with 110 FPS had become frequent. The test's timer and the system both went by the same 120 Hz, so the window was moved at a good moment for a whole run, or for a whole run just when WindowServer reads where it is. That is the test's doing; no pictures were missing.

**Not known**

- A real finger has only been tried in this one round, by one person and with the picture upright. A swipe that is not recognised is not noted separately. `touchedge docks=` in the journal says how many were recognised.
- Why that flip failed, and which register was different, is not known. It is the only case in 124 journals, and the cure has been checked only on a Mac with a simulated display.

## 27.3-0.9.11 (2026-12-31)

The model that reads text for searching photos runs on the NPU now and no longer keeps a core busy for nothing. This entry includes 27.3-0.9.10. The kernel is unchanged.

- **The system asked the NPU's service again and again to compile the same model, and was refused each time.** The model turns up to 512 words into what the Photos library is searched with. Every picture brought the question again: one core for about 3 seconds, and 67 MB written to the disk. The log had 244 of them, and 20 minutes after a start the service had used 4 minutes and 50 seconds of processor time. Now it runs on the NPU, and compiling it once is enough.
- What it needed: weights packed into 6 bits, up to 4096 operations (it was 1024), another GELU curve, convolutions of more than 2048 channels, and two operations on the processor's side, where results are checked.
- **A mistake of upstream's is corrected:** what an `einsum` needs was not counted as still needed, and could be overwritten before its turn. Every model with `einsum` could come out wrong.
- **Some very slow places on the NPU are faster,** and other models have them too: data that do not fill a vector were read number by number, which from the NPU's own memory took about 80 times as long; turns that only move an axis of length 1 are left out; the exponentials of softmax are no longer calculated twice.

**Results**

- [measured] This model on the NPU: 1050 ms when it first ran, 132 ms now, 0.9999986 like the calculation on the processor.
- [measured] Through the system's Core ML: 182 ms with the processor alone, 132 with the NPU allowed; with 27.3-0.9.9 allowing it made it 581. For comparison, an M4 Pro takes 31 ms on its processor and 16.5 on its neural engine, so there is still a long way to go.
- [host] The calculation on the processor's side against Apple's Core ML on a Mac: 0.99989 alike. 61 groups of tests pass.
- [measured] Text recognition and Live Text work as before.

**Not known**

- When 0.9.11 was first tried, the video unit's firmware reported a fatal error once (0x5000003), and the films that were being opened had no picture until the next start. It has not been seen before. Films were then shown 37 more times, 18 of them with the NPU at work, and it did not come back. The cause is unknown.
- Two runs of the window-dragging test came out at 110 and 114 FPS, while the screen really changed 119.1 and 119.3 times a second. That is the matter of the test's timer described at 27.3-0.9.9. It happens nearly every time now, and why it became frequent has not been looked into.

## 27.3-0.9.9 (2026-12-31)

Threads are made 4 times as fast, and the start is 7 seconds shorter. This entry has everything from 27.3-0.9.4 to 0.9.9.

- **A processor waits by itself, not in the firmware** (0.9.7). A core with nothing to do used to ask the firmware to let it rest. In a virtual machine that gives the processor back to the host. On the Surface it is a trip to the secure world each time, and it took about 8 µs until the core was back; whatever needs an answer of all cores waited for that too. Now it waits with an ordinary instruction (WFI), as Linux does on this chip for short waits.
- **The cores forget a whole range of addresses at once** (0.9.4). When memory is given back, the kernel has to tell every core. It did so page by page, for a processor of 2016: 137 times for the stack of one thread. Now one instruction names the range. The processor is asked first whether it can do that.
- **The first level cache is no longer emptied before each rest** (0.9.5). This was for old processors as well; this chip keeps its caches. In the same place there was a mistake: to write back more than 12 MB of memory, the kernel emptied the whole cache instead, but a core reaches only the caches of its own group, and what lay in the other group's could be left out. Now it always goes by address.
- **The processor's clock no longer drops to its lowest when programs take turns** (0.9.8, 0.9.9). A script and what it starts keep each core less than half busy, and with a still picture the clock went down to 900 MHz. Now the work of a group of cores is added up, and they get up to the clock that moving pictures get.
- **The boot menu waits 3 seconds**, not 10 (0.9.4). The loader also notes how long the firmware, the menu and the loader itself took.
- Our own code is now under the BSD-2-Clause-Patent license instead of MIT. Code from others keeps its license, see [NOTICE](../../NOTICE).
- The driver for the keyboard cover is unchanged and still has not been tried on the Surface.

**Results**

- [measured] A thread made and waited for: 57.1 µs → 14.1 µs (12.4 on an M4 Pro). Two programs through a pipe and back: 11.4 → 5.5 µs. 16 KB of new memory used for the first time: 1.06 → 0.96 µs. Each is the middle one of five runs with a still picture; the thread on 0.9.3 had three.
- [measured] Not faster: starting a small program 1.64 → 1.60 ms, a system call 154 → 152 ns, asking about a file 1.17 → 1.20 µs.
- [measured] The slowest 1% when memory is given back: about 10 µs → about 2.3 µs, compared by switching between the two ways of waiting in one kernel (0.9.6).
- [measured] From the processor's reset to the kernel: 22.0 s → 14.8 s. The firmware takes about 10.3 s of it, the menu 3.0, and the loader about 0.4 to read and check its files.
- [measured] The test for forgotten addresses (`diagnostics/forget.c`) ran 60 seconds and about 12,000 rounds on 0.9.4, and 20 seconds on 0.9.7: no core knew an old address. 6 GB of memory filled and read back, every byte right.
- [measured] A window dragged five times: the screen changed 119.3 to 119.7 times a second in all of them. Two of the runs count as 119.7 FPS with a 1% low of 101 and 104 (tier A). The other three come out at only about 110 FPS, because the test's own timer fell on the very moment when a picture is handed over, so that one picture had two moves and the next one none. It happened with 0.7.0 and 0.7.1 too. It was more frequent this time, and why has not been looked into.
- [host] 61 groups of tests pass. The three versions that change the kernel were first started and restarted completely in the emulator.

**Wrong turns**

- 0.9.5 alone made no test faster. I had taken the emptied cache for those 8 µs; it was the trip to the firmware.
- 0.9.6 was only for measuring and was not kept.
- With 0.9.7 waiting got shorter, so each core looked less busy, and the clock went down further: with a still picture, starting a program took 3.3 ms instead of 1.6. 0.9.8 repaired most of it, and 0.9.9 the rest.

## 27.3-0.9.3 (2026-12-31)

From the start of the kernel to the desktop it takes 6.2 seconds instead of 22.2.

- **All cores check the shared library cache.** macOS signs its files in blocks of 16 KB, and our kernel has pages of 4 KB. So when a file is used for the first time, the kernel reads all of it, compares it with its signature and works out a digest for every page. One core did that, some 800 MB in a second; the shared library cache, which every start needs, has 84 files with about 7 GB, and took 10 seconds. Now up to 12 cores take a megabyte each until none is left. What is checked is the same, and nothing counts before all of it has passed. Programs that are opened for the first time gain from it, too.
- The two corrections of 27.3-0.9.2 are in here as well, see below.

**Results**

- [measured] From the start of the kernel to the desktop: 22.2 s with 27.3-0.8.0, 12.5 s with 0.9.1, 6.2 s with 0.9.3 (one start each). Graphics, sound, video, NPU and Wi-Fi work.
- [measured] Accepting the signatures of 9 files of the cache (625 MB): 789 ms → 197 ms.
- [measured] Once more on this version: 16 GB of memory filled and read back, every byte right; the GPU hung twice and was back after about 0.13 s each time; dragging a window 119.5 FPS on average, 1% low 92.8 (tier B).
- [host] These functions of the kernel, taken as they are and run on a Mac: the same digests as one core gives, 660 faults put in on purpose all found, nothing from the thread checker. The test also found a mistake, since corrected: when the helping threads were fast, whoever had asked might read nothing himself, and then nobody had checked whether he may read the file.

## 27.3-0.9.2 (2026-12-31, tried and not kept)

- **A race that could crash the start is gone.** Now and then a change of the picture takes too long, and the display driver gives the hardware back, which takes up to 25 ms. But it said at the very beginning that the hardware was free. The GPU's thread took it at once and unmapped its registers, and whoever was still clearing up read an address that was not there: the kernel crashed. Now the hardware is free only when the clearing up is done, and the registers stay mapped. This has been there for a long time, and may be why a start failed now and then.
- **100 swap files instead of 5, as on a Mac.** The port had cut the number to save address space, and a program that needed the sixth gigabyte of swap was ended although the disk had 107 GB free.

**Results**

- [measured] The first start crashed after 15 seconds, the machine went back to 0.9.1 by itself, and the crash record pointed at the race above. With the correction it started; the corrected version is called 0.9.3, so that a number stands for one content.

## 27.3-0.9.1 (2026-12-31)

The start should be a good deal faster.

- With each line of text that the system prints while it starts, everything on the screen moved up by one line, and every character that changed was painted again, pixel by pixel. This panel has 360 columns and 120 rows of them, and its memory is written past the caches, so that a line took about 10 ms, and whoever printed it waited. When the drivers' own journals were taken off the screen the desktop came 18 seconds sooner, but the system's own text has paid that price all along.
- Now the text moves up by a quarter of the screen when it has reached the last row. The text and its order are the same, and it can still be photographed when something goes wrong. In single-user mode, where programs draw on the whole screen, it moves by a line as before.

**Results**

- [host] The kernel's own code with the text of a real start: 726 characters painted for a line instead of 16409, and the same text on the screen at the end.
- [measured] From the start of the kernel to the desktop: 22.2 s → 12.5 s. The drivers are ready after 1.3 s instead of 4.3.

## 27.3-0.9.0 (2026-12-31, not put on the Surface by itself, part of 0.9.1)

First support for the keyboard cover and its touchpad.

- The cover is behind the Surface's own controller (SAM). The driver asks whether one is there, reads how the keyboard and the touchpad describe themselves, and gives both to macOS' own keyboard and mouse driver. It can be put on and taken off at any time.
- The touchpad works as a mouse for now: moving and clicking. Gestures of several fingers need another mode of it, and come later.
- The light in the caps lock key is the system's to switch.
- The journal has how many reports came and how long the longest was, never which keys were pressed.
- Without a cover nothing changes, apart from a question at the start and one every ten seconds.

The protocol follows what Linux does on every Surface Pro from the 8th on, the Surface Pro 11 with a Snapdragon among them. Upstream's Lenovo laptop has no such part.

**Results**

- [host] On a model of the controller: a cover that is there at the start, put on and taken off later, taken off while it is read, 11 wrong answers, keys in the middle of questions about the battery, and noise on the line are all dealt with as intended, and the battery's figures do not suffer.
- [measured] The controller knows the question and says that no cover is there; the battery's figures are as before. Not tried with a cover yet.

## 27.3-0.8.2 (2026-12-31, not put on the Surface by itself, part of 0.9.1)

When a program hangs the GPU, only that program's work is given up, and the desktop and all other programs go on. Until now the whole desktop stood still, and only a restart helped.

- **What counts as a hang**: the desktop or another program wants the GPU, and the job that runs does not make room for five seconds; or the GPU has work and has not moved for five seconds. As long as nobody else is waiting, a job may compute for as long as it likes. The limit was 30 seconds, because a hung GPU could not be saved; now it is upstream's five again.
- **How it comes back**: the GPU and its bus are halted, its power processor is reset, the graphics part loses its power, and then both start with the same steps as when the machine starts. The part with the address tables stays on, so the programs' data stays where it is.
- **Who pays for it**: the job that hung and those behind it in the same queue are skipped, and the program is told. The jobs of all others run again from their beginning. A program that hangs the GPU three times within a minute gets no more of it.
- If the power processor itself fails, the same steps are taken.
- At most eight recoveries in a minute. If one fails it is as before: the desktop stands still, and the machine has to be restarted.
- New: `diagnostics/gpuhang.m` gives the GPU a job that never ends, for tests.

The order of the steps follows `A830Recovery` and `A830Gmu` of upstream's driver for its tablet (the same generation of GPU), compared with `a8xx_recover` of Linux. Who is skipped and who runs again was upstream's code all along and is used as it is.

**Results**

- [host] On a model of the hardware the eight ways in which it may answer are dealt with as intended: a bus that does not answer, power that does not go off, a processor that is not reset or does not come up again, and so on. No register without power is touched, which would restart the whole machine. All 14 faults put in on purpose were found.
- [host] On a model of the command processor: the job at fault is skipped, all others run to their end, the interrupt works as before, the program is refused after its third hang, and every wait ends if the GPU does not come back.
- [measured] The GPU hung on purpose four times with `gpuhang`, and came back each time. It took 0.11 to 0.14 s from the moment the hang was noticed; with the five seconds of waiting, the program was told after 6 to 7 seconds that its job had hung the GPU. The job on another queue ended as usual, and the same program could go on using the GPU. The desktop's process was not restarted.
- [measured] Dragging a window three times afterwards: 119.5 to 119.7 FPS on average, 1% low 88.7 to 105.4, about as much as it varied before.

## 27.3-0.8.1 (2026-12-31, not put on the Surface by itself, part of 0.9.1)

When memory runs out, the system now swaps a part of it to the disk as a Mac does, and no longer stands still.

- **There are swap files.** macOS keeps them on a volume of their own. The Surface has none: in its place is an empty folder that cannot be written, so the system never had a swap file. Now they are on the Data volume, in `/private/var/vm`, and encrypted before they are written (`surface-desktop/0006`).
- **The kernel is built with a Mac's options.** Upstream and we have used those for a small board like the Raspberry Pi. When memory was short it ended programs as an iPhone does, there could be 16 terminal windows at most, and so on. Now it swaps, ends nothing by itself, and has a Mac's limits. Apple's self-tests for the kernel are left out (`surface-desktop/0007`).
- **macOS gets 12.9 GB of memory instead of 12.** The largest free piece that the firmware has is 13 GB, and 64 MB of it stay with the firmware. Should there be no such piece at some start, the loader takes 12 GB as before, and the system starts all the same.
- **Up to 32 GB of compressed memory instead of 4.** What is swapped out keeps its place there, so all programs together could not have more than the machine's memory and what fits into those 4 GB. The kernel's heap uses the layout that Apple has for its own processors, with 45 GB more addresses (`surface-desktop/0008`).
- **The disk is told which places are free (TRIM).** Only within our own three partitions, and each place is checked once more right before the disk gets it. A disk that is slow at it is told less, so that it does not hold up the start or other work.
- **The watchdog can be started at any time.** Until now only a version on trial had it. Root writes the seconds (`sysctl debug.x1e_boot_wdog=300`), and the machine restarts if nobody renews them: for tests that could make it stand still.
- The room that this made is just enough for two more extensions: UDF, the format of DVDs and of Windows' installation images, and WebDAV.

**Results**

- [emulator] A program that takes more memory than the machine has: the system made 3 swap files, swapped some 2 GB out, and went on working all the time. The whole test with 6 GB took about an hour: every byte came back right, the system shut down in good order, and nothing on the disk outside our partitions had changed.
- [emulator] In one of three long memory tests the system restarted after some 20 minutes and left no crash message. It has not happened again, and the reason is not known.
- [emulator] When the firmware has no piece of 12.9 GB, the loader takes 12: a whole macOS was started and restarted that way.
- [emulator] TRIM works: right after its start the system told the disk of some 3 GB that are free, without an error and without a request that was refused.
- [host] The model of the disk knows TRIM now: many places and lengths on both sides of every partition's edges, and only what lies wholly within ours reaches the disk. All 8 faults made on purpose were found.
- [measured] It started at the first try, and macOS has 12.94 GB. With 14 GB asked for, the system swapped about 5 GB out and did not stand still, but it ended the program at the 13th gigabyte; the reason is under 0.9.2.
- [measured] Without that limit: 20 GB filled and read back, every byte right, 12 GB swapped out, everything working meanwhile. With 40 GB asked for, the system ended that one program at 32 GB; the desktop, the Dock and the Finder went on.

## 27.3-0.8.0 (2026-12-31)

The kernel has more of Apple's own extensions. Until now it had 59 groups of them and all others were cut away, and with them many everyday functions. None of those added needs hardware of Apple's.

- **Network volumes**: SMB, NFS, and what mounts them by itself.
- **Discs**: ISO 9660, audio discs, USB drives for them, and card readers.
- **USB**: sound cards and headsets, iPhones, Apple's keyboards, the service for cameras.
- **Game controllers**, **Bluetooth keyboards, mice and trackpads**, **VPN by L2TP**, and volumes in memory (tmpfs).

**Results on the Surface**

- [measured] A volume in memory works. The image of a disc can be mounted, and what is on it is the same as the originals. `automountd` runs; until now it ended as soon as it was started.
- [measured] The kernel's part of SMB loads and goes to look for the server. No shared folder was really mounted.
- Game controllers, USB sound cards, Bluetooth keyboards and mice, disc drives and VPN are not tested: there is none at hand.
- [measured] **A serious fault was found: when memory runs out the system stands still, and only a forced shutdown helps.** It happens when a program takes 5 GB more than what is in use, and in the versions before as well. Corrected from 27.3-0.8.1 on, confirmed on the Surface with 0.9.3.

## 27.3-0.7.11 (2026-12-31)

- **The system's security services run.** The kernel now has Apple's extension `EndpointSecurity`. Until now `endpointsecurityd` and XProtect, which looks for malware, ended as soon as they were started, and the system tried again and again.
- **Why 27.3-0.7.2 crashed:** the function pointers of a security extension are signed, and the signature depends on the type of the function. In the kernel that Apple has built for 27.3, `proc_notify_service_port_derive` returns a number; in the published source of the same version it does not. The signature did not fit, and the kernel ended itself at the first call. `surface-desktop/0005` corrects this one type.
- A new test (`tests/kernel/test_hooks.py`) compares the kernel's whole table of hooks with the signatures in Apple's extensions: 90 of `EndpointSecurity`, 165 of the sandbox and 32 of the quarantine, all alike. It will find such a thing in advance when we move to another macOS.

**Results on the Surface**

- [measured] `endpointsecurityd` and `xprotectd` run from the start and have not ended once. Sound, video, NPU and Wi-Fi work.
- What the number means is not published. As before, the kernel does not look at it.

## 27.3-0.7.10 (2026-12-31, does not work)

- Takes in `EndpointSecurity` once more, only for the crash record. [measured] It crashed 20.6 seconds after the start, the machine went back by itself, and the record has the whole way to the crash.

## 27.3-0.7.9 (2026-12-31)

Three improvements around the processors. Each was switched on by hand and measured in 27.3-0.7.8, and all are on by default in this version.

- **The faster cores first.** The twelve cores are two groups, one up to 3.42 GHz and one up to 4.03 GHz. The system used to take the first free core, so that small work nearly always ended on the slower group. Now it takes a free fast core if there is one, and otherwise does as before. This is XNU's own interface (`sched_perfcontrol_edge_cpu_rotation_bitmasks_set`), an empty function in our configuration until now; `surface-desktop/0004` fills it in.
- **The memory is faster while the processors work.** Until now nobody asked for a memory clock on their behalf. When the busiest core really uses 1200 MHz or more, the highest point is asked for, and 0.3 seconds after that the low one (`drivers/cpu/MemoryVote.h`). The points and the way to ask are from Linux's device tree for the X2, the idea from Guoguang's `X1EMemlat.h`.
- **The Wi-Fi tells its driver by interrupts.** Until now the driver looked each millisecond. The card's messages did reach the PCIe port, but between the port and the interrupt controller is one more switch (`PARF_INT_ALL_MASK` in Linux), which the firmware leaves off.

**Results on the Surface** (27.3-0.7.8, each switched on and off)

| | Before | Now |
| --- | ---: | ---: |
| Calculating on one thread, median of 40 | 52.7 ms | 44.6 ms |
| How often that was on a fast core | 0 times | 40 times |
| Copying memory on one thread | 27 GB/s | 33 GB/s |
| Large hash table, in and out | 7.1 million/s | 7.9 million/s |
| Reading memory on 12 threads | about 82 GB/s | 97 GB/s |
| Writing memory on 12 threads | about 48 GB/s | 72 GB/s |
| Wi-Fi thread wakes up when idle | about 1700/s | about 50/s |

- [measured] Dragging a window: 119.7 FPS on average, 1% low 101.4, tier A. With 12 busy threads beside it the 1% low is 101.8, tier A as well.
- [measured] Speed and delay of the Wi-Fi are the same as before. With the memory at the low point the screen never went without data.
- One thread still copies only about half as fast as on an M4 Mac. The memory's clock is not the whole reason.

## 27.3-0.7.8 (2026-12-31)

- Corrects the crash of 27.3-0.7.6. The three improvements above can be switched while it runs and are off by default, for the measurements.
- [measured] Each works when switched on; the results are with 27.3-0.7.9.

## 27.3-0.7.6 and 27.3-0.7.7 (2026-12-31, do not work)

- [measured] The kernel crashes some 7 seconds after the start, and the machine went back to the version before by itself.
- The reason: our drivers registered "permanent" system switches after the start, which the kernel does not allow. It was the first use of the crash record: it had the whole way to the crash, down to the line. A test now guards against it.

## 27.3-0.7.5 (2026-12-31)

- The crash record has the way to the crash, and the Wi-Fi's figures have every station of the interrupt.
- [measured] The processors' wish for faster memory did not take effect: our check accepted a width of up to 64, and this machine has 128.
- [measured] The Wi-Fi port had noted 11 messages, and the interrupt controller none, which led to the switch between them.

## 27.3-0.7.4 (2026-12-31)

- **The kernel leaves a record when it crashes.** Until now a crash stood on the screen for 10 seconds, and if nobody was there nothing was known about it. Now the kernel writes the last 512 KB of its log directly into a file on the start partition whose place is taken in advance, and the next start can read it (`installer/last_words.py`). The core of the kernel got two more of upstream's patches for it: 0019 (the ring for the log, and a call at a crash) and 0014 (a machine without memory set aside for crashes still gets to its restart).
- **A part of a film that cannot be shown has an answer.** When the video unit reports that the data of a part is wrong, the program gets the error and no longer waits for ever.
- The interrupt of the Wi-Fi is really switched on in this version, but none of the card's interrupts reaches the processor, so the driver goes on looking each millisecond. Solved in 27.3-0.7.9.

**Results**

- [emulator] A whole macOS was started, a program asked the kernel to crash, and the record was read from the image of the disk. Not one byte of the rest of the start partition was different.
- [measured] It starts as it should; video, sound, NPU and text recognition work. It was not made to crash on the Surface.
- [measured] AV1 films in 8K with pictures larger than about 2 MB still do not play (1.91 MB works, 2.24 MB does not). Such films have about 200 Mbit/s, several times what websites use. 3 of 60 parts still have no answer, exactly the 3 largest. The reason is not known.

## 27.3-0.7.3 (2026-12-31)

The same as 27.3-0.7.2, without `EndpointSecurity`.

- [measured] It starts as it should. Confirmed and installed.
- The interrupt of the Wi-Fi is written in this version, but not switched on.

## 27.3-0.7.2 (2026-12-31, does not work)

- Takes in Apple's extension `EndpointSecurity`, so that two security services that keep ending could run.
- [measured] The kernel crashes some 18 to 20 seconds after the start, and the machine went back to 27.3-0.7.1 by itself. The cause is not known: no record was left at that time.

## 27.3-0.7.1 (2026-12-31)

The core of the kernel has four more of upstream's patches, and every program calculates faster.

- **What has just been written can be read at once (0032).** A switch of the processor decides whether a program may read ahead of writes that are not finished. It is on in every Mac and was off here, which made programs that write and read all the time a lot slower.
- **The user interface's threads go first (0024)**, **less work for caches and idle processors (0025)**, and **the drivers can read the load of each core (0037)**.
- **One kind of crash is cured.** Apple's library for neural networks on the processor spreads its work over the groups of cores. Our kernel answered that there are none, and the system ended the program; the service that analyses photos had crashed more than 80 times. Now the kernel tells how many there are.

**Results on the Surface**

[measured] One thread, the best of 7 runs each:

| | 27.3-0.7.0 | 27.3-0.7.1 |
| --- | ---: | ---: |
| Counting bytes | 301 MB/s | 2559 MB/s |
| Compressing (zlib) | 18 MB/s | 29 MB/s |
| Decompressing (zlib) | 450 MB/s | 571 MB/s |
| Hash table, in and out | 3.8 million/s | 8.1 million/s |
| Sorting | 34.7 million/s | 57.8 million/s |

- [measured] The small test program that used to crash ends as it should. Video, sound, the NPU and text recognition work.
- [emulator] Before it went to the Surface, a whole macOS was started and restarted with the new core.

## 27.3-0.7.0 (2026-12-31)

- **A new version is tried first, and goes by itself if it does not work.** The start partition has the version that is known to work and the new one. The loader starts each new version once, after it has written that down in a variable of the firmware (`boot/TrialStart.h`). Unless somebody confirms the new kernel within 8 minutes, it restarts by itself and the version before comes back (`x1e-boot-wdog`, with the argument and the switch of upstream's patch 0029). Only somebody who gets into the system can confirm it, so a version that crashes, has no network or does not reach the desktop goes. `BootOrder` is not touched, and the menu has no more entries than before.
- **Upstream's stand-in `x1e-absentd` is installed.** Two of the system's services cannot run on this machine, and the kernel stops them. The system used to try again every 10 seconds, and programs that asked them something waited in vain. Now the stand-in refuses at once. The service that feeds a security processor with random numbers failed all the time as well and is switched off.

**Results on the Surface**

- [measured] Left unconfirmed on purpose, the machine restarted by itself after 8 minutes and came back with 27.3-0.5.5, with nobody touching it.
- [measured] Once confirmed it works as usual. Sound, video, the GPU, the NPU and Wi-Fi are fine.
- [emulator] Checked with the very image that was written: the first start takes the new version and the second the one before. With a damaged new kernel the machine restarts by itself and takes the one before.

## 27.3-0.5.5 (2026-12-31)

- **A film's memory is entered and taken out faster.** A film in 4K has some 50,000 pages in the video unit's table of addresses. For each of them the way was looked up from the top, with four reads past the caches, so that closing a film had the lock for 75 ms. Now the driver remembers where it is and writes each page once.

**Results on the Surface**

[measured] A film in 1080p at 30 pictures a second, while every half second a large one is opened, decodes ten pictures and is closed:

| | 0.5.2 | 0.5.3 | 0.5.4 | 0.5.5 |
| --- | --- | --- | --- | --- |
| Pictures more than one picture's time late, of 240 | 97 | 30 | 17 | 0 |
| Longest wait | 205 ms | 98 ms | 83 ms | 18 ms |
| First picture of a new film in 4K | 190–214 ms | 130–133 ms | 143–183 ms | 32–47 ms |

- [measured] 18 films up to 8K are the same picture by picture. Stopping in the middle and going on, encoding, and eight films at once work.
- [measured] Sound, the GPU and the NPU start as they should, text is recognised, and nothing crashed.
- Apple's pages in Safari have not been compared yet, and nobody has judged the new brightness by eye.

## 27.3-0.5.4 (2026-12-31)

- **New steps for the brightness slider.** There are 17 from 2 to 600 nits with 140 in the middle, each a little larger than the one before, so that they look alike. There used to be a bend in the middle: every step below it doubled the light, and every step above it added a third. The least is 2 nits instead of 5, close to Windows.
- **Other films no longer wait for one that is opened or closed.** 0.5.3 solved this only for the memory. When the driver asked the firmware to open, finish or close a film, it still had the video unit's lock until the answer came, up to 446 ms with 8K. Now the lock is free while it waits.

**Results on the Surface**

- [measured] The system uses our 17 steps. Whether they look alike has not been judged by eye yet.
- [measured] In the same test with films, 17 pictures were late instead of 30. Most of those come when a film is closed; see 27.3-0.5.5 for the reason and the cure.

## 27.3-0.5.3 (2026-12-31)

- **The brightness goes by what was measured.** By the light sensor of a MacBook, the panel's light is not in proportion to its level. All levels but the highest were darker than the system had asked for; with the slider in the middle it was about a third. Now the measured curve is used.
- **Automatic brightness no longer lowers the slider's upper end.** With automatic brightness on and a room that is not bright, a full slider gave only 300 nits on battery and 400 on mains.
- **A film that begins takes less of the video unit's time.** Its memory, some ten to some hundred MB, is made and given back without the lock and by four threads. In the background service every film is opened by its own thread.

**Results on the Surface**

- [measured] The upper end is 600 nits, the levels follow the curve, and there were no write errors. It was not measured with the sensor again, nor compared with Windows side by side.
- [measured] A film in 1080p at 30 pictures a second, while a large one is opened every half second:

| | 0.5.2 | 0.5.3 |
| --- | --- | --- |
| Pictures more than one picture's time late, of 240 | 97 | 30 |
| Longest wait | 205 ms | 98 ms |
| First picture of a new film in 4K | 190–214 ms | 130–133 ms |

- [measured] The films are the same as before, picture by picture. Two AV1 films in 8K with single pictures of about 3.5 MB still do not play, as before.

## 27.3-0.5.2 (2026-12-31)

- Models that were used in the first 90 seconds go to the NPU as soon as it is ready. Before, that could take another 5 minutes.

**Results on the Surface**

- [measured] Text is recognised 40 seconds after a restart, by the CPU. When the NPU was ready after 90 seconds the models went to it at once; recognising takes about 360 ms then, and Live Text about 490–670 ms.
- [measured] 20 models passed and run on the NPU, 306 calls without an error. Nothing crashed, and sound, the video unit and the GPU started as they should.
- Not tried by hand in Preview and Photos yet.

## 27.3-0.5.1 (2026-12-31)

The system recognises the neural engine, and Live Text works.

- **The device tree names the engine.** That is where the system looks when a program asks whether there is one. It was missing in 0.5.0, so the answer was still no. Where the services are not installed, or `surface-ane=0` hides the engine, the driver takes the entry away.
- **Models are also judged by short floats.** Upstream wants the NPU's result to be almost the same as the CPU's with 32 bits, and one miss sends a model to the CPU for ever. Some models are so sensitive to rounding that anything with 16 bits is off. Now, when the two differ, the CPU calculates once more with 16 bits, and the NPU has to be about as near as that. Espresso's models can be calculated by Apple's code only; for them there are fixed, wider limits: 3% as a whole, and 10% of the peak at any place.
- **One detour of upstream's is gone.** Four convolutions of the model that finds text took the slow vector units to pass the old test. With the matrix unit a tile takes 26.6 ms instead of 42.7, at the same precision.

**Results on the Surface**

| | 0.4.4, no neural engine | 0.5.1 |
| --- | --- | --- |
| Recognising text, six lines in Chinese and English | does not work | about 370 ms |
| Live Text | does not work | about 480–680 ms |
| Classifying a picture | 55 ms | 50 ms |
| Finding faces | 28 ms | 36 ms |
| Cutting out the subject | 125 ms | 133 ms |

- [measured] Live Text gave the same text, letter for letter, eight times in a row. Before the NPU has started the CPU calculates, and recognising takes about 1–1.5 s.
- [measured] Ten pictures and eight kinds of recognition compared with the neural engine of an M4 Mac: the confidence of the main classes differs by 0.006 at most, and the subjects that are cut out are the same.
- [measured] Of 14 pictures of signs the Surface missed the large headline in 4; the Mac missed or misread it in 2. With the CPU in the NPU's place the results were the same letter for letter, so the NPU is not wrong. Apple's machines scale pictures with hardware that we do not have, which may be the reason; that is not proven.
- [measured] The two services take no CPU time when idle. Right after recognising they can have 560 MB of memory. After one or two models that goes down to 62 MB within half a minute, after twenty models to 220 MB within about three.
- [measured] Two models that describe pictures cannot be translated and are left to the system.
- The service that analyses photos (`mediaanalysisd`) has often crashed in the CPU's calculating library before, which has nothing to do with this. It has not been seen since 0.5.1 started, but that is not long.

## 27.3-0.5.0 (2026-12-31)

The system's Core ML and Live Text are connected to the NPU.

- **Why.** Apple's models for recognising text accept only a neural engine and fail without one; they do not go back to the CPU or GPU. So with 27.3-0.4.4 text in pictures and Live Text do not work at all (measured).
- **The system sees a neural engine.** The driver offers it as soon as the Data volume is there and does not wait for the NPU, for a program usually asks only once. The NPU starts 90 seconds after the system, and until then the CPU calculates.
- **Two services, upstream's.** `x1e-npud` has the NPU and calculates for all programs. `x1e-aned` is there in place of Apple's service for the neural engine and translates models for the NPU. Each model is calculated three times by both the NPU and the CPU, and goes to the NPU only when the results are the same; otherwise it stays with the CPU.
- **Not as upstream:** a request reaches only pictures of the program that asks, which the system looks up as that program, and no internal table of the system is read. The service reads and writes pictures through a door of its own that does not need the NPU. No model is given to the CPU for ever because the NPU was not there. The services no longer write a file every two or three seconds.
- The NPU sees the processor's caches, so a program's memory is no longer synchronised by hand. Pictures still are, for the GPU may have written them.
- The installation switches Apple's `com.apple.aned` and `com.apple.aneuserd` off and changes no system files. `ane.sh --remove` brings everything back, and the boot argument `surface-ane=0` hides the neural engine.

[host] There are model tests of requests there and back, whose pictures they are, services that end in between and answers that come too late, and tests of installation and removal.

**Results on the Surface**

- [measured] The driver offers the neural engine 6.5 seconds after the system has started, both services work, and the NPU starts as before.
- [measured] The system still believes that there is no neural engine; see 27.3-0.5.1. With a test program that was made to see it, the whole way works, and text is recognised correctly.

## 27.3-0.4.4 (2026-12-31)

The NPU's matrix unit works, and products with numbers of 4 bits are right. Nothing changes in daily use yet: the system's Core ML and Live Text are still not connected.

- **The matrix unit.** It is taken as Qualcomm's own code does it (ggml-hexagon): the fast memory and the unit are asked for in the cached mode, and the thread that uses the unit locks it. The 8 MB of fast memory have to be one page, for a calculation that crosses pages ends the program. While another program has the unit, the vector units calculate instead.
- **Numbers of 4 bits.** The vector units' inner float format (qf32) has more bits in a register of this generation than in memory. A product that is zero has a very small exponent; when the compiler put such a value aside in memory, it came back 2²⁵⁶ times as large. Fourteen functions of upstream's module do that. Every step is turned back into an ordinary float at once now, and the compiled code is checked for places that were missed.
- **"Unsupported" is `0x14`,** in the library and in the kernel, so that installed programs can load the module that calculates.
- `npu-check` has a step for numbers of 4 bits, and matrices of which half is zero. It makes sure that step 6 really used the matrix unit and no longer takes the vector units' result for it.
- The sources of the module, the library and the speed test are still upstream's; these changes are applied when they are built.

**Results on the Surface**

- [measured] `npu-check` passed all seven steps. Not one number was wrong, and the largest error from 64×64 to 1024×1024 was 0.0156.
- [measured] The matrix unit: 657–711 GFLOPS for a single product of 1024×1024, 783 GFLOPS for one after the other, 1.61 TFLOPS for a graph of eight layers, and no failure in a stress test of 500. In 27.3-0.4.3 the vector units made 77–87 GFLOPS for 512×512, now it is 245–384.
- [measured] Products with numbers of 4 bits are the same as the processor's own, within 0.000002.
- [measured] When two programs use the NPU at once, the first has the matrix unit and the second takes the vector units. Both results are right.
- [measured] The compiler has another set of float instructions, which need no inner format and which Qualcomm uses from V79 on. All their results were 0 on this NPU, for a reason not known, so they are not used.
- [measured] Products of 8-bit integers (W8A8) in upstream's speed test are still wrong. Loading the biases in the order that Qualcomm uses from V79 on did not help, and the reason is not known. Upstream uses them in the speed test only.
- [measured] Installed and after a restart, `npu-check` passed all seven steps again. Sound, video, Wi-Fi, Bluetooth and the display started as they should, and the machine did not restart by itself.

## 27.3-0.4.3 (2026-12-31)

It corrects that the NPU said nothing when a module was to be loaded, and that a program could not end.

- **Every call has the number of its thread.** The NPU has a thread of its own for each thread that calls it, and calls with the same number wait for each other there. All of them had the number 1, and the call that waits for the NPU's own wishes is always open, so all others stood behind it for ever. Linux and Guoguang's driver give the real number.
- **Programs can end.** The system puts a lock around every program's door, and to close it all calls have to be over, which the one above never is. The lock is left out now, and the driver itself sees to it that nobody is inside.
- Making and ending a program have numbers of their own, so that one without an answer does not hold up the next.
- [host] The NPU of the model has threads now, and the system of the model has that lock. Both old mistakes are noticed.

**Results on the Surface**

- [measured] Both corrections work: the NPU asks for its files, and programs end as they should.
- [measured] The library that is installed on the Surface still cannot load the module that calculates. This generation asks for a file in a newer way, which the library does not know. It answered "unsupported" with 5, but Qualcomm's number is `0x14`, so the NPU did not go back to the old way.
- [measured] With `0x14` in a test build the module was loaded in 10 ms and `npu-check` passed all six steps. Products of matrices from 64×64 to 512×512 are the same as the processor's own, with 0.0156 as the largest error, at about 77–87 GFLOPS for 512×512.
- [measured] **The matrix unit is not used.** Locking it returns 2, and step 5 was really calculated by the vector units. Those parts of upstream's speed test that need the matrix unit fail or give wrong results. Products with numbers of 4 bits (Q4_0) are wrong, too, for a reason not looked into yet.
- Video and the other devices are not affected, and the machine did not restart by itself.

**Not done yet:** `0x14` in the library that is installed, and the matrix unit.

## 27.3-0.4.2 (2026-12-31)

The NPU starts, and a program can be made on it, but the module that calculates cannot be loaded; see 27.3-0.4.3.

- **Nothing changes in daily use yet.** This is the ground floor: the system's Core ML and Live Text are not connected, and only root's programs can use it.
- 90 seconds after the system has started, the NPU's processor (Hexagon, CDSP) is started, connected and asked once for its abilities, and then it is open to programs. Upstream's Yoga restarted by itself three times when its NPU was started right after the desktop, for a reason that was not found, so this waits a while.
- After a start that broke off, the next one goes without the NPU. The boot argument `surface-npu=0` switches it off.
- Programs come in by upstream's interface, so Guoguang's library, his module that calculates and his speed test work unchanged. Each program has its own space of addresses, and the NPU reaches only the memory that it was lent.
- `npu-check` goes in six steps from the simplest to the hardest and compares every result with the processor's own.
- The firmware comes from the owner's own Microsoft driver package, by `installer/internal/npu.sh`, and is not in this repository. Without it the NPU is not started.
- [Linux] The places in memory, the streams, the numbers of the firmware and the rails are those of the X2's device table and Linux's drivers. The rails CX and MXC are shared with the display and stay at their highest.

[host] All tests pass. The NPU of the model runs programs, asks for files, and fails at any moment.

**Results on the Surface**

- [measured] The NPU's processor starts 90 seconds after the system, is ready in less than a second and stays so; the machine did not restart by itself. It says that it is a V81 with 8 MB of fast memory.
- [measured] A program was made on the NPU in 30 ms.
- [measured] Loading the module that calculates got no answer for 8 seconds, `npu-check` stopped at step 1, and it could not end.
- Sound, cameras, video, touch and rotation are not affected.

**Not known yet:** the module uses a matrix instruction that Qualcomm's own library for this generation never uses, and which may not be supported.

## 27.3-0.4.1 (2026-12-31)

Improvements to touch, Wi-Fi and Bluetooth, and a correction of the GPU's interrupt.

**The GPU's interrupt**

- After switching it on, the check only asks whether it is on and a level, and no longer for its group. 27.3-0.4.0 gave it up wrongly for that.

**Touch**

- A tap in the upper left corner goes to the system, so the Apple menu opens. That corner was ours before, for a long hold there turned the picture; now that the picture turns by itself, the hold is gone.
- Taps, drags and swipes from the side within 35 points of the right edge go to the system, too. Only one finger that slides up or down along that edge sets the brightness.
- While a finger is on the screen the panel is read every 2 ms; it was always 8 ms before.
- After an error it is repaired up to three times, counted anew after a minute without one. It was once before, and with a second error touch was gone until a restart.

**Wi-Fi**

- The card takes its country from what the access points around announce, if more than half of them agree, and only before it joins a network. Until now the country was unknown, with the most careful rules.
- The system is told once more after it has fetched the results of a scan. This part is from Guoguang's project (287888c).
- The interface `awdl0`, which AirDrop needs, is switched on as upstream has it (boot argument `x1e-awdl=1`).

**Bluetooth**

- The serial line goes from 115200 to 3.2 Mbaud, by upstream's command and without loading firmware. A controller that refuses stays at 115200, and before the system shuts down or restarts it goes back to 115200, at which Windows looks for it.
- It receives while it sends, wakes a sleeping controller before a command, and loses no events while the system is slow to read.
- Bluetooth searches less while AirDrop uses 2.4 GHz.

[host] All tests pass, among them 336 modelled Bluetooth controllers and a modelled panel with 120 reports a second.

**Results on the Surface**

- The user found nothing wrong with scrolling in System Settings, the Apple menu in the upper left corner and the right edge.
- [measured] The GPU's interrupt is used: about 15,000 in 4 minutes, none missing. The driver knows 0.016 ms after the GPU has finished on average, and 0.09 ms at most. By looking it was 0.087 ms on average and 0.68 ms at most. The difference is smaller than expected, so this may not have been the main reason for the choppy scrolling.
- [measured] Up to 122 touch reports a second, without an error or a repair. The panel says that it supports a pen.
- [measured] Wi-Fi joined by itself after the start and learnt its country, on which 2 of 3 networks agreed. The system's own speed test gave about 836 Mbit/s down and 91 up; it was not compared with older versions.
- [measured] Bluetooth went to 3.2 Mbaud, which the controller keeps after a reset, without an error.
- [measured] Six films are still right in every picture.

**Not known yet:** pairing over Bluetooth, AirDrop, and whether Bluetooth is fine in Windows after a restart have not been tried.

## 27.3-0.4.0 (2026-12-31)

The picture turns by itself, the motion sensors, and the GPU says when it has finished. The first two work on the Surface; the last one was not used.

**The picture turns by itself**

- Held upright or upside down, the picture follows. The system's WindowServer turns the picture and the places of the touches; we only tell it which edge is up, as in [yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) (7e6ee045).
- Lying flat nothing changes, and another way of holding it counts after 0.6 seconds. A picture turned by hand stays until the machine is held another way.
- Upside down, the left and right speakers change places. In landscape the left volume button is the louder one, in portrait the upper one.
- It needs a program in the background as well. After the first installation it is locked until the directions of the sensor have been checked: `/usr/local/libexec/surface-rotation unlock`.
- One finger held in the top left corner for 3 to 8 seconds and lifted turns the picture by 90 degrees; sliding along the picture's right edge changes the brightness.

**Motion sensors**

- The accelerometer, the gyroscope, the compass, gravity and orientation are read through the audio processor and given to the system as one standard HID sensor. The accelerometer always runs, slowly; the others only while a program reads them.

**The GPU says when it has finished**

- The driver looked only every 1 to 4 ms whether the GPU had finished. When one program's picture has to wait for another's, that time was lost. Now the GPU's interrupt at the end of a job is used. [inferred] The choppy scrolling in System Settings may have to do with it.
- It is tried 5 seconds after the desktop has come, first only noted, and relied on after 10 seconds. If it does not come, too many are missing or it never stops, the driver looks by itself again and remembers that for the next start. `sysctl debug.surface_gpu_interrupt` shows and switches it.

**Corrected while merging**

- The volume buttons of a turned picture were made for "the right one is louder", the opposite of what holds since 27.3-0.3.4.
- The installer `devices.sh` replaced all of `/private/var/db/surface-2076`, and the video unit's firmware in it would have been lost. It now brings only what is in its folder, file by file.

[host] All tests pass. [emulator] On the branch the picture was turned by 90 and 180 degrees, with the pointer in its place.

**Results on the Surface**

- [measured] The picture turns the right way in all four directions, within about a second. The user confirmed the places of the touches and the volume buttons as well.
- [measured] All five sensors give readings: about 9.9 m/s² of gravity when standing in landscape, in the directions that were inferred. While no program reads them, all but the accelerometer are off.
- [measured] The GPU's interrupt was not used; the driver went on looking by itself. The check after switching it on wanted to read back the interrupt's group, which the interrupt controller does not show on this machine with a secure world (it read `a002`). The interrupt itself was on.

**Not known yet:** whether the speakers really change places upside down, for no sound was played. Whether scrolling gets smoother with the interrupt has to wait for the next version.

## 27.3-0.3.9 (2026-12-31)

It corrects the broken pictures of films in Safari.

- **A film that stands at its first picture and then goes on no longer falls apart.** Safari decodes the first picture, has the decoder hand over all that is on its way, and only then goes on. For that the helper program sent the unit a DRAIN command, with which it forgets the pictures it has decoded. The next ones had nothing to build on: grey with coloured remains, some of them missing, and sometimes the film stood still.
- The unit hands over every picture at once in the order of decoding, and [measured, 0.3.8] H.264, HEVC, AV1 and VP9 do not need the command. Now the pictures are simply awaited, and it is only sent if nothing comes for a second.
- This part is upstream's, whose present version has it too. [code] It has been there since 27.3-0.3.1.
- Up to 32 pictures may wait to be decoded instead of 8. One more was refused before, and all that followed it were broken.
- [host] A new test decodes a picture, finishes and goes on, and hands in 30 at once. Both old ways are noticed.

**Results on the Surface**

- [measured] Decoding one or a few pictures, finishing and going on: in 9 cases no picture was wrong or missing. With 27.3-0.3.8, 32 of 39 were wrong and 7 missing in the same test.
- [measured] 21 pictures that Safari drew of three films while playing, looping and jumping were brought back, and all are right. The colours of the bars are within 1 of what the same web engine draws on a Mac.
- [measured] Every picture of 20 films is still the same as ffmpeg's, and none was refused.
- The user confirmed that films in Safari look right.
- [measured] Twelve films at once on a web page: those with 30 frames a second show about 27, those with 60 show 50–52, and the page itself keeps 60. The test films begin again every 2–4 seconds, with a pause each time. A single film in 4K60 without a loop shows about 55. Played at its own rate by the system's player component, no frame is missing.
- [measured] Power of the whole machine on battery: about 8.2 W idle with the display on, 15 W with one film in 4K60 on a web page and 20 W with twelve films at once.

**Not known yet:** how much of that is the video unit, which stays on. It is never off, so there is nothing to compare with.

## 27.3-0.3.8 (2026-12-31)

It corrects the sudden restarts when a film is played. Films in Safari have broken pictures, see 27.3-0.3.9.

- **The video unit is no longer switched off when idle.** Since 27.3-0.3.1, after 20 seconds without a film its firmware was unloaded and its power taken, and the next film started it anew. That step was ours: upstream never switches it off when idle, and Linux takes its power but leaves the firmware loaded. Now it is as upstream has it: on from the start, and off only when the system shuts down or restarts.
- [measured, 0.3.7] The sudden restart happens in such a new start: at the 13th the whole machine stood still, the network with it, and about 7 seconds later the chip was reset. It was about 7 seconds with 27.3-0.3.6 too. A kernel crash waits 10 seconds first and an ordinary restart takes less than 2, so it was neither. [inferred] An access to the hardware was never answered. Which step it is has not been found; this way is not taken any more.
- **27.3-0.3.1 to 27.3-0.3.7 all have this fault.**

**Results on the Surface**

- [measured] Ten rounds of 24 idle seconds and then a film were without a restart. The video unit was never started anew.
- [measured] 20 films from 200×144 to 8K in H.264, HEVC, AV1 and VP9: every picture is the same as ffmpeg's.
- [measured] Encoding runs at about 65 frames a second in 4K and 209 in 1080p. HEVC with 10 bits is still encoded by the CPU, and slowly.
- [measured] Five films played at their own rate by the system's player component are right in every picture. The same films are broken in Safari.
- The left volume button turns the volume up and the right one down, as the user confirmed.

**Not known yet:** how much power it costs to leave the unit on. That has not been measured.

## 27.3-0.3.7 (2026-12-31)

**Do not use this version.** Playing a film after the video unit has rested can still restart the machine, which happened once in 13 times.

- **Before memory goes back, the video unit can no longer find it.** When a film was over its memory went back to the system, but the old addresses stayed in the unit's table, as upstream has it. The unit keeps its registers while it has no power, and when it gets power again it may go on writing to the old addresses, where the system has its own memory by then. [inferred] This is why 27.3-0.3.4 and 27.3-0.3.6 restarted: all three times within a second or two after the unit had rested without power and was woken.
- **While the firmware runs, the processor has no mapping of its memory any more,** as in Linux.
- **AV1 films lose no pictures any more.** A part of an AV1 film often brings hidden pictures that are kept for later. They were taken for a part without a picture, and the one to be shown was lost. [measured, 0.3.6] 15 of 60 were missing, since 27.3-0.3.1.
- **AV1 films whose height is a multiple of 16 no longer stand still** (1440p, 4K, 8K). [measured, 0.3.6] The unit answers only if the film is different from what it was told, and now it is told a size that the film never has. VP9 is treated alike.
- **Copying costs less:** the few surfaces that a film uses again and again have their pages entered only once (`drivers/video/HeldSurfaces.h`). [measured, 0.3.6] Of the 17 ms for a picture in 8K most went into that.
- [host] The firmware of the model sends hidden pictures now, says nothing to a size it already knows, and no memory may be given back that the unit can still find. All three old ways are noticed.

**Results on the Surface**

- [measured] What is inferred above about the restarts is wrong: the machine still restarted, see 27.3-0.3.8.
- [measured] Nine films in AV1 and VP9 from 1080p to 8K: every picture is the same as ffmpeg's. 1080p runs at 400–550 frames a second, 4K at 125–170, 5K at about 77, AV1 in 8K at about 40 and VP9 in 8K at about 54.
- [measured] HEVC in 8K60 went from about 63 to 80 frames a second, H.264 from about 66 to 84, HEVC with 10 bits from about 35 to 58, and all their pictures are right.
- [measured] Two AV1 films in 8K with single pictures of about 3.5 MB do not play: the unit reports damaged data. One with pictures of 1.6 MB and 100 Mbit a second is fine. The cause is not known.

## 27.3-0.3.6 (2026-12-31)

**Do not use this version.** Playing a film after the video unit has rested can restart the machine, which happened twice.

- **Films that are open at once are no longer limited by the kernel's address space.** In 27.3-0.3.5 all their buffers took addresses of the kernel, of which this port has few: they were full after about 690 MB, and the seventh film of the size on Apple's pages could not be opened. Most buffers are used by the video unit alone and have no such address any more. What goes in and the pictures that come out are now in the 1.5 GB that the kernel keeps for large buffers.
- **Films in 8K are decoded.** Pictures and all other buffers had one address space, in which a film in 8K found no room. Now there are two, one of them for pictures alone, as in Linux (the patches for glymur of November 2026, v12). Pictures may be up to 8192×4352, and 7680×4320 fits with 8 and with 10 bits. A single picture of the film may have 13 MB instead of 4 MB.
- **The video unit's codec runs at 655 MHz instead of 533,** the highest step that Linux has for this chip.
- **Large pictures are copied by four threads together** (`drivers/video/PictureCopy.h`). [measured, 0.3.5] A picture in 4K takes 5.6 ms, most of it for entering the memory page by page. In 8K that would be about 21 ms, too long for 60 frames a second.
- **All films together may take 2.5 GB of memory;** what is beyond that is decoded by the CPU.
- [host] The model in the tests has the limits of the kernel's addresses and both address spaces. The buffers' sizes follow Linux's formulas; by calculation there is room for one film in 8K, six in 4K, four in 4K with 10 bits or 16 in 1080p. The threads that copy did 4500 pictures under each of two checkers without a fault.

**Results on the Surface**

- [measured] HEVC and H.264 in 8K60 are decoded at 62–66 frames a second, HEVC with 10 bits at 32–40. All 120 pictures are the same as ffmpeg's, and 18 rounds in a row were without a fault.
- [measured] Open at once without a failure: 14 films of 2072×1264, 16 in 1080p, 6 of 6016×1384, 5 in 4K or 4 in 4K with 10 bits. The eight films with the banner among them are all decoded by the video unit, almost at their full rate.
- [measured] What a picture costs the helper program: 1.3 ms instead of 1.7 in 1080p, 4.1 instead of 5.6 in 4K, 7.6 instead of 8.9 in 4K with 10 bits.
- [measured] The chip keeps the video unit's and the processor's caches right by itself.

Qualcomm gives 8K60 for decoding and 8K30 for encoding with this chip; only decoding is done here, and the encoder still ends at 4096×2176.

## 27.3-0.3.5 (2026-12-31)

It corrects a serious fault of 27.3-0.3.4: several films at once could all stand still, or even restart the machine.

- **Buffers for films are no longer asked for in one piece of physical memory.** Upstream wants that for all up to 4 MB, and it is not needed, since the video unit's table names every page. When the free memory is in small pieces, the kernel goes through all of the memory and moves pages that are in use, about half a second for each buffer, and nobody gets to the video unit meanwhile.
- **When the video unit is reset after an error, it is stopped before its memory is given back.** Upstream does it the other way round, and the unit could write into memory that already belongs to somebody else. Found by reading; it has not been seen on the machine.
- [host] The memory in the tests is now all in separate pages, and nobody can ask for a piece in one run. The order of the reset is tested as well, and the old one is noticed.

**Results on the Surface**

- [measured] The same eight films about a minute after the start: nothing stood still, and there was no restart. Six were decoded by the video unit from beginning to end, almost all at their full rate. Two of 2072×1264 could not be opened, for the reason told under 27.3-0.3.6.
- [measured] It does not depend on free memory: with 3 GB free only six could be opened, and with 20 MB left five were fine.
- [measured] The pictures of the 6016×1384 banner are the same as ffmpeg's, point by point. Apple's own decoder for the CPU has wrong colours in the right half at this width, on an Apple Mac as well.

**Not known yet:** whether the restart with 27.3-0.3.4 had the same cause. The time and the circumstances fit, but nothing was left of the journal from just before it.

## 27.3-0.3.4 (2026-12-30)

**Do not use this version.** Several films at once can all stand still, and once the machine restarted. The cause is told under 27.3-0.3.5.

- **The volume buttons change places:** the left one makes it louder, the right one quieter. 27.3-0.2.1 had turned them round after what the user had reported then; now it is as before that.
- **Up to 16 films are decoded at once instead of 2.** Each had a fixed place of almost 1 GB of addresses, however small it was. Now a film finds room by its size when it is opened, and gives back what it does not need after the first picture (`drivers/video/VideoRoom.h`). These are only addresses; the memory is still what the film uses.
- **Pictures may be 8192 wide instead of 4096,** and 4352 high. The number, the size and the load altogether are limited as in Linux for this chip. What has no room (8K, for example) and films with a side below 96 are still decoded by the CPU.
- **While one film waits for its next picture, others use the video unit.** Before, nobody could.
- **A full queue makes the sender wait, and no message is lost.** One that was lost made its film stand still for good.
- **A film that stands still asks for news four times a second** instead of two hundred times.
- [host] Films opened, shrunk and closed at random more than ten thousand times never share an address, and 16 films decoded at once each get their own pictures; the helper program passes on all 960 pictures of 16 films. The size of every buffer was compared with Linux's formulas for 460,000 sizes, and none is too small. By calculation there is room for 5 in 4K with 8 bits, 3 in 4K with 10 bits, 14 of 2072×1264 or 16 in 1080p; each takes about 305, 523, 113 and 85 MB of memory.
- [measured, 0.3.3 for comparison] Eight films at once (two of 200×144, one of 6016×1384, five of 2072×1264): all decoded by the CPU, with about 18 seconds of CPU time in 4 seconds.

**Results on the Surface**

- [measured] A banner of 6016×1384 is decoded by the video unit: four seconds of it take 2.5 seconds of CPU time instead of 6.5. The addresses from 0x25800000 on can be used.
- [measured] Two small films and three of 2072×1264 at once: all in hardware and at their full rate, with 4.7 seconds of CPU time in 4 seconds for the whole machine. With six of 2072×1264 it is 54–57 frames a second on average, close to the limit of the unit.
- [measured] Eight films with the banner among them: the first time the machine restarted after a few seconds, and by the power chip's record it did so itself, without a loss of power, heat or a watchdog. The second time all stood still after 57 pictures, and memory came at about half a second for every 4 MB.

## 27.3-0.3.3 (2026-12-30)

Safari gets the video unit as well:

- [measured] In 0.3.2 Safari still has its films decoded by the CPU (one and a half cores for H.264 in 4K60), since its sandbox does not let it open the video unit.
- **Only Safari's process for films is let in.** The kernel lets in by name, and all of Safari's processes begin with the same one, so the driver also asks for the mark that Apple has given to this process alone. The one that runs what web pages bring does not have it and stays outside. This is the way of UniXNU and of Leo Zhang's PianoVideo.

**Results on the Surface**

- [measured] Safari with a film of its own disk in H.264, 4K60: its process for films goes from 156% of a core to 6%; the helper program takes about 23%.
- [measured] Safari with YouTube: the site sends AV1, and the video unit decodes it; the helper takes about 7%. In 0.3.2 the CPU decoded the same film, at about 60%.
- [measured] The moving pictures on Apple's own pages are mostly films in H.264 and HEVC, but most of them are still decoded by the CPU. The video unit decodes two at once, and by the order in which they were opened both places were held by films of 200×144, so that the large ones after them (up to 2880×2160) found none; banners of 6016×1384 are wider than the limit of 4096. Both limits come from upstream's code. [upstream docs] Linux allows this video unit 16 films and pictures of up to 8K.

**Not known yet:** the pictures of VP9 and AV1 have not been compared one by one, and VP9 has not been tried by itself in Safari.

## 27.3-0.3.2 (2026-12-30)

Video in hardware works on the Surface. This version corrects 27.3-0.3.1, in which the video unit did not start and sound and automatic brightness stopped as well.

- **The secure world is asked by one at a time.** In 0.3.1 the video unit and the audio processor called it at the same moment. It deals with one call at a time and told the other to wait (2), an answer that we did not know and took for a failure. The call that was left behind then kept the audio processor from starting. Now all drivers stand in one line, and "wait" is dealt with as Linux does it. The two calls at the GPU's start stand in the same line.
- What the video unit does during its self-test is written to the journal in detail.
- [host] Four threads make 1200 calls at once, and each gets its own answer. A call that comes in front without standing in the line is waited for by number.

**Results on the Surface**

Sound and automatic brightness are back. The built-in H.264 and HEVC films are decoded right, and the encoder passes its self-test. The films below are decoded at their own pace, and the CPU time is that of the whole machine:

| | Frames a second, 0.3.0 | Frames a second, 0.3.2 | CPU time, 0.3.0 | CPU time, 0.3.2 |
| --- | ---: | ---: | ---: | ---: |
| 4K60 H.264, 3 s | 23 | 60 | 9.0 s | 1.9 s |
| 4K60 HEVC, 3 s | 60 | 59–60 | 7.5 s | 1.9 s |
| 4K60 HEVC with 10 bits, 3 s | 60 | 60 | 14.8 s | 2.0 s |
| 1080p60 H.264, 4 s | 60 | 60 | 3.4 s | 2.1 s |
| 1080p60 HEVC, 4 s | 60 | 60 | 4.9 s | 1.9 s |

- [measured] Without a pace: 158 pictures a second for H.264 in 4K, 167 for HEVC, 121 with 10 bits, and 319–433 in 1080p.
- [measured] Five films with 1020 pictures: the pixels that were compared are the same as when the CPU decodes them. The three in 4K are also the same as from an Apple Mac's hardware.
- [measured] Encoding: 55 and 63 pictures a second in 4K with H.264 and HEVC, about 180 in 1080p with H.264. Of 600 to 900 pictures each none is missing, and all can be decoded.
- [measured] The moving wallpaper of the desktop (4K HEVC with 10 bits) uses it by itself. It goes off after 20 seconds without a film and starts again for the next one.
- **Two changes to the helper program** (`drivers/video/helper/patches/`), without a new kernel. Upstream's answers "busy" when the encoder cannot keep up, which ended every export in 4K; now only a live recording loses pictures. When a large key picture filled the queue to the program, it was given up with the next one, 8 to 12 of 600; now the rest waits for room.
- [measured] Safari still decodes by the CPU, see 0.3.3.

## 27.3-0.3.1 (2026-12-30)

On the Surface the video unit did not start, see the end of this section. Do not use this version any more: sound and automatic brightness do not work either. Video in hardware: films and screen recordings go to the chip's video unit (Iris, VPU 3.6) and no longer to the CPU.

- **Ported from Guoguang's project** (Snapdragon Hackintosh `eaa3489`, `stage1-kc/native-video`, BSD-2-Clause-Patent); its side towards macOS goes back to Leo Zhang's PianoVideo. The protocol, the decoder, the encoder and the helper program are used as they are. H.264 and HEVC are encoded and decoded, VP9 and AV1 only decoded, up to about 4K, two films at once at most.
- **What knows this chip is new:** power, clocks, access to the memory, and the firmware's start (`drivers/video/VideoPower.h`, `VideoStart.h`). The X2 has another kind of PLL, other places for nearly every clock, and another order for on and off, and without a hypervisor on this machine we arrange ourselves what the firmware may reach.
- **First the proof, then the use.** Every start decodes two small built-in films first and compares each picture; only when all are right does the system see the unit. The encoder has a self-test as well; if that fails, the unit only decodes. If a start stops in this step, the next one leaves it out.
- **Off when nobody uses it.** After 20 seconds without a film the firmware and the power go off, and on again for the next one.
- **It needs a file that is not in this repository:** the video firmware from Qualcomm's graphics driver for Windows, v2026.10.1. The one in Microsoft's driver (built on January 5, 2026) takes a chip with one codec for one without [upstream docs], and the installation refuses it.
- [host] Power and start ran on a model of the chip in 27 cases; each step failed once on purpose, and nothing was left on afterwards. One of the cases has the real firmware. During development the model found two faults that would have stopped the whole machine.
- [host] The engine ran 30 sessions with a model firmware that answers by the protocol: the unit can reach all 162 pieces of memory that it is given, and errors, resets, and going off and on again work.
- [host] Every buffer size of the decoder was compared with Linux's rules for this generation, and none is too small.

**Results on the Surface**

- [measured] The video unit got its power, its clock runs at 533 MHz, and its access to the memory is set up, all at the first try. It stopped where the secure world is asked about the firmware (answer 2), so the system never saw the unit, and the CPU decodes films as before.
- [measured] In the same start the audio processor did not come up: no speakers, microphones or automatic brightness. The reason and the correction are in 0.3.2.
- [measured] For comparison, decoded by the CPU at the pace of the film: 4K60 H.264 reaches only 23 frames a second; 3 seconds of 4K60 HEVC take 7.5 seconds of CPU time, and 14.8 with 10 bits.

**Not known yet:** whether QuickTime and Safari use it, and how much work it takes from the CPU. Linux has had it running on the X2 Plus variant of this model [upstream docs].

## 27.3-0.3.0 (2026-12-30)

The GPU gets four command rings, so that the desktop can go ahead of other programs:

- **The reason for the lost registers is found.** Each switch of command rings used to set 41 registers to 0, and everything drawn afterwards was empty, so all programs had to share one ring. The cause is in the command processor's own microcode: when the ring has no privilege, it passes over the packet that sets it up (`CP_ME_INIT`) and does not know which registers to put back.
- **One more bit is written before the command processor starts** (`RBPRIVLEVEL` of `CP_APRIV_CNTL`). The microcode itself sets this bit for a while in every switch, and the Surface has been through that at every start since 27.3-0.0.17.
- **There are two safeguards.** If the start's own checks find that a switch still loses registers, one ring is used as before. A note on the disk says that this way is being tried: if the GPU does not start with it, the next start goes back to one ring; if something ends the machine later, the second time does. It counts as working after a minute with the desktop and 200 switches.
- **A switch may take up to 30 seconds.** Upstream allows 5 and then resets the GPU. We cannot reset it by itself yet, and a shorter limit would let one long computation take the desktop with it.
- [host] The microcode ran on a Mac in Mesa's emulator, with our own setup packet and list of registers: without the privilege it puts back none, as measured on the Surface, and with it all 155. `build.py microcode` repeats this; the microcode stays out of the repository.
- [host] The 17 tests of the rings pass, 15 of them for the ways in which a start and its checks can go.

**Results on the Surface**

A window moves by itself for 15 seconds at 120 Hz. "GPU busy" means that another program keeps the GPU occupied with computations of about 36–38 ms each.

| | 0.2.8 | 0.3.0 |
| --- | ---: | ---: |
| As a rule: average | 119.7 FPS | 119.7 FPS |
| As a rule: slowest 1% | 103.5 FPS | 101.1 FPS |
| GPU busy: average | 12.9 FPS | 110.3 FPS |
| GPU busy: slowest 1% | 10.9 FPS | 53.6 FPS |
| GPU busy: from handing in a frame to seeing it (median) | 232 ms | 13 ms |

- [measured] Rings are switched as they should be: all 41 registers are there, the 6 checks of the start are right, there were 1262 switches in the first minute, and no GPU error. The microcode now knows where the list of registers is.
- [measured] All 360 of TurnipMetal's own test cases pass.
- [measured] A program that is interrupted gets the right results: while the window moved, another program drew 255 pictures of about 46 ms and did 255 computations of about 46 ms, all the same in every byte; the computed numbers are also the ones that an Apple Mac gets.
- [measured] The gain is smaller when a single job is very heavy: during that comparison the window averaged 52.8 FPS, and 27.4 for the slowest 1%. 0.2.8 was not measured with it. [inferred] The GPU gives way only when a small part of the work is done, so the heavier each part, the longer the desktop waits.
- [measured] The program that keeps the GPU busy got about 27% less done in the same time. [inferred] The desktop drew more than eight times as many frames, and their time comes from it.
- [measured] `level=` in the journal is 0, which is not what was expected, but the microcode has taken the list and all registers come back. What this value of the saved record means is not clear.

**Not known yet:** whether more complex programs such as games always stay right when they are interrupted, and whether it is stable over a long time. Recovering a GPU that hangs is not part of this version.

## 27.3-0.2.8 (2026-12-30)

It corrects small writes by many programs at once, which had become slower:

- **The CPU's clock no longer drops to its lowest while the disk is busy.** The programs and the disk's driver wait for each other in turns, no core counts as busy, and so the clock went down to its lowest, where every step takes several times as long. A busy disk now counts like frames that are being shown: the clock does not go below the level of the start. About 0.1 s after the disk has stopped everything is as before. The few reads and writes of the system now and then do not count.
- **Helper threads are no longer woken without need.** When one is awake and looks for work, no other is woken.
- [measured] The reason (0.2.7, after the disk had rested, several programs writing 4 KiB anywhere in one file): 76, 32 and 23 MB/s with 1, 4 and 16 programs; 90, 86 and 84 MB/s with four cores kept busy. With a file for each program it was about 2700 MB/s, so the disk itself is not slow.
- [inferred] The file system lets writes to one file go one at a time, so several programs that write to the same file are not faster than one.
- [host] The driver's own lines that wake the helpers ran with real threads: 54,000 jobs, none forgotten, and the check for data races found none.

**Results on the Surface**

| Past the system's cache | 0.2.6 | 0.2.7 | 0.2.8 |
| --- | ---: | ---: | ---: |
| Random writes of 4 KiB in one file, 1 program | not measured | 76 MB/s | 112 MB/s |
| The same, 4 programs | not measured | 32 MB/s | 107 MB/s |
| The same, 16 programs | not measured | 23 MB/s | 101 MB/s |
| Random writes after much reading and writing, 16 programs | 107–116 MB/s | 67–79 MB/s | 95–125 MB/s |
| Written in order, 1 program, 8 MiB | 2140–2320 MB/s | 2780–2840 MB/s | 2800–3000 MB/s |
| Written in order, 4 programs, 1 MiB | 2822 MB/s | 5374 MB/s | 4660–4740 MB/s |
| Read in order, 1 program, 4 MiB | 3240–3420 MB/s | 3822 MB/s | 4640–4800 MB/s |
| Read in order, 4 programs, 1 MiB | 3710–3790 MB/s | 5530 MB/s | 6510–6820 MB/s |
| Random reads of 4 KiB, 1 program | 25–32 MB/s | 31–32 MB/s | 32–34 MB/s |
| Random reads of 4 KiB, 32 programs | 315–331 MB/s | 416–460 MB/s | 380–460 MB/s |

- [measured] It starts normally, and there was no error and no second try. Twice 2 GiB were written, read back and compared byte by byte: all the same.
- [measured] After the disk has stopped, both groups of the CPU go down to 902 MHz again.
- [measured] In the first minute after the start the same random writes (16 programs) gave only 70 MB/s, and 95–125 in the seven runs after that. [inferred] The system was still busy then, and the disk had just been given several GB.
- [measured] Four programs that write in order get less than with 0.2.7, which was measured once, for 0.7 s; 0.2.8 was measured four times, for up to 1.5 s, and always gave about 4.7 GB/s. The cause was not looked for.
- The measuring tool is in the repository now: `diagnostics/diskspeed.c`.

**Not known yet:** how much more power it takes while the disk is busy.

## 27.3-0.2.7 (2026-12-30)

It brings the internal SSD closer to its own limit:

- **Three helper threads copy the data and answer the system.** In 0.2.6 the driver's one thread did all of that, and it was the first to reach its limit, before the disk. Still only that one thread talks to the disk and decides the order; the helpers cannot reach the disk. For a single small request they are not called, for waking them takes longer than the copy.
- **42 commands at once** instead of 15: 12 large ones of 128 KiB each and 30 small ones of 16 KiB, in the same 2 MiB as before.
- The memory of a request is now made ready by whoever asks, and no longer by the driver's thread.
- [measured] The reason: in 0.2.6, reading in order hardly got faster with more than 6 commands at once (6: 2902, 15: 3252, 48: 3242 MB/s). With commands of the same size, the system got more than 3700 MB/s when it asked for 1 MiB at a time, so the time was lost on our side.
- [host] 241 rounds on the model of the disk pass, 24 of them with three real threads, and the check for data races found none. Six protections were taken out on purpose, and the tests noticed each one. On the emulated NVMe disk, with 42 commands at once, everything is right.
- [host] The whole macOS under load on the emulated disk passed as well, with a clean file system.

**Results on the Surface**

| Past the system's cache | 0.2.4 | 0.2.6 | 0.2.7 |
| --- | ---: | ---: | ---: |
| Written in order, 1 program, 8 MiB | 965 MB/s | 2140–2320 MB/s | 2780–2840 MB/s |
| Written in order, 4 programs, 1 MiB | not measured | 2822 MB/s | 5374 MB/s |
| Read in order, 1 program, 4 MiB | 991 MB/s | 3240–3420 MB/s | 3822 MB/s |
| Read in order, 4 programs, 1 MiB | 1035 MB/s | 3710–3790 MB/s | 5530 MB/s |
| Read in order, 128 KiB, 15 at once | not measured | 3252 MB/s | 4889 MB/s |
| Random reads of 4 KiB, 1 program | 31 MB/s | 25–32 MB/s | 31–32 MB/s |
| Random reads of 4 KiB, 16 programs | 33 MB/s | 253–299 MB/s | 302–306 MB/s |
| Random reads of 4 KiB, 32 programs | 30 MB/s | 315–331 MB/s | 416–460 MB/s |
| Random writes of 4 KiB, 16 programs | 38 MB/s | 107–116 MB/s | 67–79 MB/s |

- [measured] It starts normally, all 42 commands are in use, and there was no error and no second try. Before and after the measurements 2 GiB were written, read back and compared byte by byte: all the same.
- [measured] Two figures are lower than with 0.2.6: random writes, and random reads by 48 programs at once (250 against 310 MB/s). The reason for the random writes was mainly the CPU's clock, see 0.2.8.
- [upstream docs] A review measured about 5200 MB/s read and 4600 written for the PM9C1b of the same family (the 2280 one), so reading and writing in order are close to the limit of the disk itself.

## 27.3-0.2.6 (2026-12-30)

Only the way in which the disk's driver waits changes:

- **It really stays on the processor while it waits for the disk.** 0.2.5 used the system's `IODelay(3)`, which on this machine puts the thread to sleep and wakes it again, some ten microseconds and more each time. Now it stays for the first 0.3 ms, and for 50 µs after a request has ended, for whoever waited for it usually asks for the next piece at once.
- [measured] The reason: on 0.2.5 a single random read of 4 KiB took 150–180 µs, and 109–143 µs while two cores were kept awake.
- [host] A test checks that the driver's thread never goes to sleep while commands are under way.
- [host] The whole macOS under load on the emulated disk passed again.

**Results on the Surface**

| Past the system's cache | 0.2.4 | 0.2.5 | 0.2.6 |
| --- | ---: | ---: | ---: |
| 2 GiB written in order | 965 MB/s | 2830 MB/s | 2140–2320 MB/s |
| Read in order, 1 program | 991 MB/s | 2460–3210 MB/s | 3240–3420 MB/s |
| Read in order, 4 programs | 1035 MB/s | 3600–3920 MB/s | 3710–3790 MB/s |
| Random reads of 4 KiB, 1 program | 31 MB/s | 23–28 MB/s | 25–32 MB/s |
| Random reads of 4 KiB, 16 programs | 33 MB/s | 197–252 MB/s | 253–299 MB/s |
| Random reads of 4 KiB, 32 programs | 30 MB/s | 240 MB/s | 315–331 MB/s |
| Random writes of 4 KiB, 16 programs | 38 MB/s | 84–103 MB/s | 107–116 MB/s |

- [measured] A single random read takes 129–131 µs again, as on 0.2.4; measured once more after the processor had gone down to a low clock, it was 162 µs.
- [measured] It starts normally, with no error and no second try. 2 GiB written by 8 threads, read back and compared byte by byte: all the same.
- [inferred] Writing in order is slower than in the one measurement of 0.2.5, perhaps because the earlier measurements had just written more than 30 GB, and the disk had not yet cleared its fast area. Not verified.

## 27.3-0.2.5 (2026-12-30)

The internal SSD gets faster:

- **Up to 15 commands at once** instead of one at a time (`drivers/storage/NvmeDisk.h`, `DiskLanes.h`). Each has a place of 128 KiB of its own. The memory for the disk grows from 256 KiB to 2 MiB and is still one piece; if there is none that large, it is 7 commands or 1. Upstream sends one at a time as well; this part is our own.
- **The checks for safety are the same:** every command still goes through one place, which still checks before a write that it is within our own three partitions. The disk can still reach nothing but this one piece of memory.
- The order is kept: first come, first served; reads and writes of the same sectors are done one after the other; and when data has to be on the medium, everything before that ends first, and everything behind it waits.
- [measured] Before the change, on the Surface: 991 MB/s read and 965 MB/s written in order; random reads of 4 KiB 31 MB/s with one program, and only 33 MB/s with 16. Copying 128 KiB takes about 9 µs, so the time was lost in waiting, not in the processor.
- [host] The model of the disk ends commands late and out of order, with passing errors among them: in 24 rounds of 400 overlapping requests, the result is the same as if each had been done alone. Five protections were taken out on purpose, and the tests noticed each one.
- [host] A whole macOS started from the emulated NVMe disk; six programs wrote at once, all was read back from the disk and compared, and the system shut down: every file is whole and the file system is clean. 3.0 GB were read, with 15 commands under way at once and no error.

**Results on the Surface**

| Past the system's cache | 0.2.4 | 0.2.5 |
| --- | ---: | ---: |
| 2 GiB written in order | 965 MB/s | 2830 MB/s |
| Read in order, 1 program | 991 MB/s | 2460–3210 MB/s |
| Read in order, 4 programs | 1035 MB/s | 3600–3920 MB/s |
| Random reads of 4 KiB, 1 program | 31 MB/s | 23–28 MB/s |
| Random reads of 4 KiB, 16 programs | 33 MB/s | 197–252 MB/s |
| Random writes of 4 KiB, 16 programs | 38 MB/s | 84–103 MB/s |

- [measured] It starts normally, all 15 commands are in use, and there was no error and no second try. 2 GiB written by 8 threads, read back and compared byte by byte, twice: all the same.
- [measured] Random reads by a single program got slower: 150–180 µs instead of 131. The cause is the way of waiting, which 0.2.6 corrects.
- [measured] A check of the file system in use found nothing wrong until it came to the encryption keys, where it stopped: `Device not configured`. [inferred] That needs Apple's security chip and has nothing to do with reading the disk.

## 27.3-0.2.4 (2026-12-30)

It merges the work on the battery from the branch `surface-pro-x2e-next`:

- **A charger** that comes or goes is seen within about half a second; it used to take about 3 s. The charger alone is asked for twice a second, and everything is read again at once when it has changed (`drivers/battery/Charge.h`).
- **"Full"** follows the charge. The SAM calls a full battery "discharging", and that was passed on as it was. Short pauses in charging at 99% no longer change the symbol.
- The system can read the design capacity, the capacity in mAh, the cycles and more, all of it from the SAM. The serial number is not passed on, only a number made from it.
- A charge a little above full, other numbers for the charger and a charge that is limited on purpose are no longer treated as errors.
- The SAM's temperature sensors are asked for their names. One that is named after the battery gives its temperature.
- **With 2% left and no charger, the system shuts down by itself in good order.** It takes three readings in a row, and never happens in the first two minutes. Programs cannot ask whether something is to be saved. `sysctl debug.surface_lowest` changes the percentage, and 0 switches this off.
- The search for the right volume button of 0.2.1 to 0.2.3 is gone; the buttons' driver reads three fixed places only.
- [host] All 51 groups of tests pass. The shutdown was tried twice in a whole macOS in the emulator, with a clean file system afterwards.

**Results on the Surface**

- [measured] The user took the magnetic charger off and put it back: both changes were read, and the system's power log went to the battery and back to external power within the same second. No reading failed.
- [measured] At 100% the system says that charging is complete, and no longer that the battery is discharging. The design capacity is 6791 mAh, a full charge now is 7171 mAh, with 1 cycle. The errors about the battery that the system's power service wrote every 3 s are gone.
- [measured] The 9 temperature sensors are named `I_RTS1` to `I_RTS5`. None is named after the battery, so no battery temperature is shown.

**Not known yet:** below 95%, how long it takes until the battery is really charged; the automatic shutdown on the Surface (it works in the emulator).

## 27.3-0.2.3 (2026-12-30)

It corrects a mistake of 0.2.2:

- **The volume no longer goes up by itself.** The driver takes three fixed places only: the left button, the right one and power. It no longer looks for a button by itself, and no other pin can change the volume, whatever it does. A test checks that.
- The right button is still read from pin 5 of the chip with the number 11 on the second bus, and only if that pin is set up like the left button's. [inferred] For the same reasons as in 0.2.2.
- Until the right button has worked once, for ten minutes at most, every change of every input pin goes to the journal, up to eight for each. So if this pin is the wrong one, a few presses show in the journal which one it is.

**Results on the Surface**

- [measured] **Both volume buttons work**, confirmed by the user. Each was pressed 10 times and read every time. The right button is on this pin: when it was pressed, it was the only one of the 104 inputs that changed.
- [measured] The volume no longer changes by itself.
- [measured] 30 Hz passed its proof at the start again, and the other devices had no error.

**Not known yet:** whether dark pictures flicker when the rate changes; the frame rate while dragging a window has not been measured again since 0.2.0.

## 27.3-0.2.2 (2026-12-30)

Only the right volume button changes:

- **The right button is read from pin 5 of the chip with the number 11 (a PMH0104) on the second bus.** [inferred] 0.2.1 read all 121 pins. Among the few that are set up like the left button's (an input with a pull-up that rests high), it is the only one that was not being looked at, and the others did not change while the right button was pressed.
- Until it has been pressed once, the driver still looks at the few other inputs that rest high. If one of them is pressed twice within ten seconds, that one is used instead.
- [host] The tests model the expected pin, another pin, a bouncing one, and too many pins.

**Results on the Surface**

- [measured] **This version is faulty and should not be used: the volume goes up to the maximum by itself.** Another pin (number 12 of the chip with the number 3 on the second bus) changed twice by itself 5 s after the start. The fallback took it for the right button, and from then on it raised the volume every few seconds. The right button therefore did nothing either.

## 27.3-0.2.1 (2026-12-30)

Two changes:

- **Volume buttons:** the left one now makes it quieter and the right one louder. In 0.2.0 the left one was the wrong way round, and the right one was not read. [measured] While the right button is held, the bit that the documents name (RESIN) does not change; that device tree had only inferred it from Qualcomm's reference board. The driver now reads the pins of all power management chips once at the start, recognises the right button at its first press, and reads that pin from then on. The chips are only read, never written.
- **30 Hz while the picture stands** (`drivers/display/PanelStill.h`): after a second without anything new, each refresh gets longer. A new picture, a move of the pointer or a change of the colours ends the wait at once, so nothing comes later than before. Scrolling and dragging stay at 120 Hz. The method is from yzddmr6/onepluspad-2pro-macos (c19de4b5). That panel is on DSI and this one on DisplayPort, so the panel also has to be told to follow refreshes that vary.
- Nobody has used this on this chip, so every start proves it first, for about half a second: that refreshes get longer, that a long one ends early, that the panel does not lose the signal, and that everything is as before afterwards. If any of it fails, the panel stays at 120 Hz and the reason goes to the journal.
- An administrator can switch it off with `sysctl debug.surface_still=0` and on with `=1`; reading 2 means that it is at 30 Hz now. The boot argument `surface-still=0` leaves it out altogether.
- [host] The tests model every way in which the panel and the display engine can fail, and check that each kind of flush ends the wait.

**Results on the Surface**

- [measured] **30 Hz passed the proof at the start:** 29.93 Hz when made longer, 21 µs to end one early, 119.75 Hz afterwards, and the panel's word on the signal did not change. In the first minutes it was used 6 times, for 48 s in all, without an error.
- [measured] The left button is read. The right one was not recognised: the firmware has 104 pins switched on as inputs, the driver had places for 48, and it was not among them. 0.2.2 corrects that.

**Not known yet:** whether dark pictures flicker when the rate changes; how much power it saves; whether touch is affected.

## 27.3-0.2.0 (2026-12-30)

It merges the work on buttons, fan, time and screen from the branch `surface-pro-x2e-next`:

- **The volume buttons** reach the system (`drivers/buttons/`). The power management chips are only read, never written. The power button can be read, but the system is not told of it yet: it would put the Surface to sleep, and nothing wakes it. Holding it still switches the machine off.
- **Fan:** every start tells the SAM to use the "balanced" profile, and its speed is read. When and how fast it turns is up to the SAM, and it may stand still under a low load. `sysctl debug.surface_fan` shows the speed.
- **The time at the start** comes from the SAM. Every start used to begin on 2026-12-02 until the network gave the right time.
- **Colours of the screen:** it is described with the colours that this OLED reports, not as sRGB, which made them too strong. Night Shift now really changes the picture. [upstream docs] The registers' addresses are from Linux's table for this chip.
- **Brightness:** the maximum goes from 500 to 600 nits, the panel's own figure for a full picture. A write that fails counts for that time alone; it used to end all changes until the next start.
- **When the display is switched off**, the panel really goes dark. The system is set not to switch it off by itself, so this does not happen in everyday use.
- **Variable refresh:** the start reads once whether the panel and the chip support it. That only goes to the journal; the display does not change.
- [host] All 51 groups of tests pass.

**Results on the Surface**

- [measured] Fan: it stands still when idle, began to turn after about 75 s with all 12 cores loaded, at about 3000 turns a minute, and stopped by itself once it had cooled down. The SAM's highest temperature was 47.6 °C.
- [measured] Time: set 5 s after the start; the SAM's clock is in UTC.
- [measured] Screen: 82 colour matrices came and all were shown, without an error. The user confirmed that the brightness can be adjusted.
- [measured] Variable refresh: the panel says that it supports it; the chip's registers read 0.
- [measured] Volume buttons: the left one made it louder, which is the wrong way round, and the right one did nothing. 0.2.1 corrects both.

**Not known yet:** how the colours and Night Shift look; switching the display off; whether the new description of the colours changes the frame rate while dragging a window.

## 27.3-0.1.14 (2026-12-30)

It makes the speakers loud enough:

- **The sound plug-in 1.1 processes the loudness** (`drivers/audio/hal/Loudness.h`): it takes out the low tones that small speakers cannot play, raises everything by 12 dB, and turns down the loudest moments with a limiter that looks 5 ms ahead, on both sides together and without distortion.
- **The driver's speaker level goes from -3 to 0 dB.** [upstream docs] That is what Linux gives this model, provided there is a limiter in front. The amplifiers still use their lowest gain, and their protection is unchanged. The two parts have to be installed together.
- [host] Tested: no input gets a peak above -0.5 dB; a pure tone at full scale stays pure (anything else is below -100 dB); a signal like music is 7.6 dB louder with the same peaks; it takes 0.05% of one core.
- The installer leaves files alone that are the same already. If the camera app were replaced, the system would forget its extension.

**Results on the Surface**

- [measured] The user confirmed that the speakers, the microphones and the cameras work normally. The speakers, still very quiet in 0.1.13, are no longer a problem.
- [measured] The audio processor was ready after 1.8 s and played twice without an error. The system's log notes one "IO Overload" whenever playback starts, and none after that. The cause was not looked for.
- [measured] Up to the user's confirmation, the drivers' journal of this start has no record of the microphones or a camera being opened. The last records are from 0.1.12: the microphones twice, 915 pictures from the front camera. The cameras' code has not changed since then; the microphones' level has.

**Not known yet:** the loudness compared with Windows ([upstream docs] Notebookcheck measured a maximum of about 84.9 dB for this model under Windows); how recordings sound at the microphones' new level; the rear camera in apps.

## 27.3-0.1.13 (2026-12-30)

Only the levels changed:

- **The speakers are 9 dB louder.** The driver held them back by 12 dB for safety, and now by 3 dB. [upstream docs] That is the limit Linux gives all such machines as long as there is no active speaker protection. The amplifiers still use their lowest gain, and their protection is unchanged.
- **The microphones are 16 dB louder**, as in Guoguang's settings. It was 0 before.
- [host] A test checks that the level cannot go beyond this limit.

**Results on the Surface**

- [measured] Louder than 0.1.12, and no error from the driver. The user still found it very quiet at 100% system volume. 0.1.14 deals with that.

## 27.3-0.1.12 (2026-12-30)

It corrects two problems found with 0.1.11 and removes the temporary start for registering the cameras.

- **All sound ended once the microphones were opened:** the audio processor stopped itself and left the words `Island SCID 12 is not configured`. [upstream docs] To save power it works from the system cache alone at times. Linux sets up its shares at boot (`llcc-qcom.c`; number 12 is ISLAND1), and we did not. The three shares that belong to audio are now set up before it starts (`drivers/audio/CacheShare.h`). Shares that are set up already, and those of other parts, are left alone.
- **No picture from the cameras:** the driver asked for more alignment than needed for the picture memory. The system therefore looked for 38 MB in one physical piece, found none, and the driver could not be opened. It now uses scattered memory, mapped page by page. Memory pages are 4 KB on this machine, and the places that assumed 16 KB are corrected.
- The menu is back to two entries, macOS and Windows, and the loader no longer accepts the arguments with relaxed protection.
- [host] A new test simulates scattered memory and checks the mapping page by page. It also checks the values written for the cache shares.

**Results on the Surface**

- [measured] The three cache shares for audio were empty before and are set up now. The microphones were opened twice, and the audio processor did not stop again.
- [measured] **A camera works in Photo Booth**: the front camera delivered 915 pictures without an error. After closing, it lost its power and its light went off.
- [measured] The speakers work, but the user found them far too quiet. The system volume was at 46%. 0.1.13 adjusts this.

**Not known yet:** how smooth the camera picture is and how its colours look (waiting for the user), and the rear camera in apps.

## 27.3-0.1.11 (2026-12-30)

Only two things changed:

- **Ambient light:** right after its start, the sensor part of the audio processor is not ready and refuses the first question. It is now asked again every second, up to 30 times, but not while sound is playing or recording.
- **A start for registering the cameras (optional):** the system accepts a camera extension signed only by us just in a start with one protection relaxed (`CSR_ALLOW_UNTRUSTED_KEXTS`). [upstream docs] Guoguang measured on 27.3 that normal starts can go on using it once it is registered. So the start partition can be built with `--camera-once`: the menu then has one more entry, chosen with the 3 key and never the default. Versions after the registration no longer have it.
- [host] The same files that would be written were tried in QEMU: the normal start, Windows and the new entry all work.

**Results on the Surface**

- [measured] **The ambient light and automatic brightness work.** The driver opened the sensor at the first repeated question and read about 174 lux and 2900 K. The user confirmed automatic brightness.
- [measured] The camera extension was registered. It stayed valid after a start with the usual protection, and both cameras are in the system's list.
- [measured] Opening a camera failed: there was no picture, and the camera got no power.
- [measured] The audio processor stopped once the microphones were opened. The speakers went silent with it until a restart.
- The causes of the last two and their corrections are under 0.1.12.

## 27.3-0.1.10 (2026-12-30)

This version turns the **speakers, the microphones, the ambient light sensor and the two colour cameras** into real drivers and removes the debug interface of 0.1.9.

- **Sound and ambient light** (`drivers/audio/SurfaceAudio.cpp`). It starts the audio processor, gives the speakers and the microphones to the system's sound service (the plug-in is in `drivers/audio/hal/`), and hands the light readings to the system as a sensor of Apple's own kind, for automatic brightness.
- **Cameras** (`drivers/camera/SurfaceCamera.cpp` and `drivers/camera/cmio/`). Front and rear, 1280×720, up to 30 pictures a second, with the exposure following the light. One at a time.
- [measured] The cores of both drivers first ran unchanged in the debug program of 0.1.9 on the Surface: playing and recording alone, together and switched off in turn, three rounds each, without an error; light at 171 lux and 2925 K; both cameras twice in turn, 60 pictures each time, without an error. The sound there was silence, and the pictures were the cameras' own colour bars.
- **Privacy:** only the system's sound service gets at the microphones, and only its camera service at the cameras. For other programs the system asks the user as always. A camera gets power only after its light is on, the light goes off after the power, and the memory of the pictures is cleared after use.
- **The speakers have an upper limit:** the amplifiers use their lowest gain, their protection is set to the published values for this model, and the digital volume is another 12 dB lower. [upstream docs] Linux allows this model up to -3 dB as long as there is no active protection.
- Each driver has a switch: `surface-sound=0` and `surface-camera=0` in the boot arguments. If the machine stopped during the last start or use, the next start leaves that driver out once.
- The firmware and settings come from the owner's own Microsoft driver package. `installer/internal/devices.sh` puts them on the Surface; they are not in this repository. Without them both drivers do nothing.
- [upstream docs] To draw its dot for cameras and microphones the system needs a file that cannot be found on such systems, and the desktop ends because of it. The installer adds a link, as Guoguang does.
- [host] New tests cover the sound buffers, the timing, the camera settings, the picture processing and the sensor files.

**Results on the Surface**

- [measured] The finished driver started the audio processor, which was ready after 1.7 seconds. The speakers and the microphones appear in System Settings and became the default devices.
- [measured] **The speakers work.** The system's own player played test tones left, right and on both sides at 70% volume. The user heard all of them, and the sound was clean. The driver reported no error.
- [measured] The system's sound services `coreaudiod` and `audiomxd` had been switched off when the system image was prepared, and had to be switched on once.
- [measured] The ambient light did not work: the driver asked too early and did not try again after the refusal. 0.1.11 corrects this.
- [measured] The driver of both cameras is ready. The extension is not registered yet, so apps do not see the cameras.

**Not known yet:** the microphones within the system, music and louder volumes, automatic brightness, the cameras in apps, and whether the audio processor ends properly at shutdown.

## 27.3-0.1.9 (2026-12-30)

A version for development only, to get the speakers, the microphones, the cameras and the ambient light sensor going. **It brought nothing to use**; the drivers are in 0.1.10.

- **A debug interface for development only** (`diagnostics/SurfaceLab.cpp`). A developer can try the hardware step by step over the network on the running system, without a new kernel each time. It opens a fixed list only, to root and administrators. **It lowers the security of the machine**, so 0.1.10 no longer has it.
- The change of 0.1.8 (the graphics driver has its own number) is included; 0.1.8 was never installed by itself.

**Results on the Surface**

- [measured] The audio processor is ready after about 0.3 seconds. There is no hypervisor, so its way to the memory has to be set up by us.
- [measured] Stopping the audio processor after it has begun to talk restarts the whole machine a few seconds later. It happened twice. Asking it to finish first prevents that.
- [measured] The audio block must not be read before it has power and clocks: one read restarted the machine, once.
- [measured] All 200 pieces of 2 seconds arrived from both microphones. The test only worked out the loudness and kept no recording.
- [measured] The ambient light sensor read 171 lux and about 2900 K. It only accepts readings at certain fixed rates.
- [measured] Front 3840×2640 and rear 4076×2806 at 30 pictures a second, 300 pictures of colour bars each without an error. The user looked at real pictures: direction and colours are right. The rear camera's dots are BGGR; GRBG, as earlier notes had it, is wrong.
- [measured] If the next picture is asked for too late, the part that writes to memory stays idle. After two pictures without a result it is asked again, a method Guoguang already had.
- [measured] Both amplifiers (WSA8845) were identified, and 68 protection registers match the published values. A 440 Hz tone of one second at -30 dB of full loudness was clearly heard by the microphones, about 15 dB above the noise. Nothing louder has been tried.
- [measured] The gain register of the amplifiers is inverted: a higher number is quieter. The code says so, and a test watches it.

## 27.3-0.1.8 (2026-12-30)

Never run on the Surface by itself. The aim is that **the graphics driver has a number of its own** and is no longer renamed with every version, so that the first start of 27.3-0.1.7, which had no desktop, does not happen again. It does what 27.3-0.1.7 does.

- [host] The files of the graphics driver have not changed since 27.3-0.0.20, but each version gave them another name. Its number is now the version in which it last changed: `SurfaceTurnip_27_3_0_0_20`. [measured] That folder has long been on the Surface, with the same contents as the one in use, so this update needs no driver to be installed.
- The number is `SURFACE_DRIVER_ID` in `platform/Version.h`; the kernel, the test program and the scripts read it there. The sums of the files are in `drivers/gpu/turnip/driver.sums`. A test fails when the driver has changed and its number has not.
- [upstream docs] Guoguang's project and TurnipMetal give the driver a fixed name and replace it in place. We keep a number: an older kernel then never loads a newer driver, and going back to an older version is safer.
- **An update looks for the driver before it writes the start partition.** The new `installer/internal/start.sh` first makes sure that the driver which the new kernel asks for is on the system, whole and with a good signature. If anything is wrong it stops and writes nothing. `installer/start_update.py` reads the driver's name from the very kernel that is to be written.
- [host] Tried on a disk image: with the driver missing, with other contents, with an extra file and with an incomplete image it refused, and nothing on the disk changed. With the right driver it wrote and read back the same, the partitions on both sides stayed as they were, and the old start partition was kept.
- [host] The same files that are to be written start in QEMU: the menu, macOS and Windows, from the external and from the internal disk. QEMU does not have this GPU, so that the graphics driver loads can only be seen on the Surface.

**Not known:** the result on the Surface.

## 27.3-0.1.7 (2026-12-30)

**"Shut Down" switches the machine off now.** Until now it started again at once. There was more than one reason, and four things are changed. Confirmed on the Surface on 2026-12-30: the screen goes dark and the machine stays off until the power button is pressed.

- [measured] The power management chip's older records have two shutdowns. Both times the chip did switch off, and the next start came from the same input signal (`0x1910`). So macOS went through those shutdowns to the end, and the machine was woken afterwards.
- [inferred] The signal is from the Surface's own controller (SAM). It has not heard that the system ends, and keeps the machine on.
- **First fix: the controller is told.** At the start it hears that the system runs and the screen is on, at a shutdown that the screen is off and the system ends. [upstream docs] The four notices are those of Linux's `surface_aggregator` driver, which sends them on every Surface with a Qualcomm chip. A restart does not send the last two.
- **Second fix: the machine's own firmware (UEFI) switches it off.** Until now the processor was asked directly (PSCI). The loader now leaves a map of the memory that the firmware needs, and a new driver, `platform/SurfaceOff.cpp`, calls the firmware as the very last step. [upstream docs] Linux does the same by default on arm64.
- **Third fix: process 1 may end at a shutdown without a kernel panic.** The volumes are unmounted first, and sometimes `launchd` then cannot read a page of its own and ends; the kernel panicked and reset the machine. [host] Seen in QEMU, not every time. Guoguang's kernel patch `0028` is for the same problem. We did not have it until now, and use its first two parts as they are.
- **Fourth fix: the disk does hear of the shutdown now.** "Before the machine is switched off, the disk is told to shut down normally", as 27.3-0.1.5 says, never happened there nor in 0.1.6. The kernel only tells the drivers that have registered with priority, and ours had used the other way. The file systems are unmounted and flushed before that point, and no damage to data was found.
- When the firmware's call fails or comes back, the old way follows. A restart still goes the old way, which has always worked.
- Each start also reads the state of that input signal once, for the journal. Should the machine still not stay off, that is direct evidence.

- [host] Four cases with a real macOS in QEMU: the firmware switches off; a restart goes the old way; when the firmware's call crashes or comes back, the old way still switches off. Each time the disk had been told first. With the third fix four more shutdowns in a row went well, and in two of them process 1 did end. QEMU has no controller like the Surface's, so the four notices are only tested on a model.

**On the Surface**

- [measured] The shutdown works: the machine stays off until the user presses the power button. The chip's record says "shutdown", and the kernel did not panic. From the end of the old system to the start of the new kernel it took about 54 seconds, with the user's wait before the button in it; a restart takes about 28.
- [measured] "Restart" works too: the new kernel starts about 25 seconds after the old system has ended, and the desktop is there about half a minute later, with no errors.
- [measured] The controller accepted the notices at the start, and the firmware's way to switch off was ready.
- [measured] When the user presses the power button, the chip records `0x1910` as well, and no power button of its own. So the signal alone does not tell a start by itself from a press of the button, and what is said above about its source stays inferred.
- **The first start had no desktop.** The graphics driver's folder has the version in its name, and this update had only written the start partition, without the driver under its new name. The program that draws the screen found no graphics device within 30 seconds and ended, again and again. A copy of the same driver under the new name brought the desktop back at once, without a restart. From the next version on the graphics driver has a number of its own, which changes only when its contents do.

**Not known:** which of the four fixes keeps the machine off. It has been shut down once on the Surface.

## 27.3-0.1.6 (2026-12-30)

**macOS now starts from the internal SSD.** It took three tries; what went wrong in the first two is fixed.

- [measured] **It starts without the T5**, and the firmware has kept the entry.
- [measured] Speed of the internal SSD (a file of 4 GB, past the cache): 1193 MB/s writing and 1017–1255 MB/s reading in sequence, 26 MB/s for random 4K reads, 49 MB/s for random 4K writes. Eight readers at once get no more than one, because the driver sends one command at a time. The disk itself can do more.
- [measured] From the internal SSD the desktop is there after 28 seconds, and Wi-Fi is on the network after 7.2. Both USB ports work, the mouse and the keyboard are recognised, the picture is as usual, and the disk had no errors.
- [measured] The script in Windows made the three partitions at the first try. Copying 150 GiB went at 340 MB/s on average, with everything read back, in about 15 minutes.
- **First fix:** on the way from the T5's menu to the internal SSD the firmware crashed before it handed over. The T5's loader had been unloaded while the firmware still had a callback into it. It is not unloaded any more.
- **Second fix:** the system's container was 1 MB larger than its partition, and macOS did not open it. The tool that makes the image and the installer both check the size now.
- **Third fix:** the script that makes the start partition used old sources, so the first fix had not really been written. The script is corrected.
- These were corrected on the internal SSD directly, on the Surface. The kernel is the same, so the version is still 0.1.6.
- The test of the start only waited for the loader's last word and missed the crash after it. It now has to see the kernel run, with the very files that are to be written.
- **Not tried yet:** going to Windows from the menu, and the restarts of a Windows update. The installation files on the T5 are still the ones from before the fixes and must not be used again until they are renewed.

What follows was written before the test; the first two points under "Not known" have an answer now.

The aim is to **start macOS without the T5**, beside Windows on the same disk. The steps are in [macOS and Windows on the internal disk](internal-disk.md).

- **The internal SSD can be written to, but only our own three partitions** (start, iSC, system). The driver finds them in the disk's table: exactly one of each of three types, and no other partition over them. Otherwise the whole disk stays read-only. Windows' partitions, its recovery and the table itself are never written. Each request of the system is checked, and once more right before it goes to the disk.
- Writing, flushing and the idea of a list from the disk's table follow Guoguang's `X1ENVMeBlock.cpp` (eaa3489, MIT). His list goes by a range of sectors that is compiled in; ours by partition types of our own, so nothing has to be compiled again for another machine.
- **The system can start from the internal SSD.** Its driver then begins at once and does not wait for the T5. Empty USB ports keep no other driver from starting. Before a USB controller is touched, its power and clock are looked at; without them it is left alone.
- **Every start begins with a menu.** It is on a partition of ours, goes on to macOS after ten seconds, and has Windows as the other choice. Windows' start partition and the firmware's order (BootOrder) are not changed. Each time the menu runs, it asks the firmware to come back here at the next start, once (BootNext). Should the menu fail to run, the start after that is Windows'.
- The T5's menu has one more entry, for the system on the internal SSD. It is only shown when there is one.
- **The system on the T5 is not changed when it is copied.** A Mac reads it into an image, gives the image new APFS identities and puts it into the free space of the T5. The Surface copies that to the internal SSD byte by byte and reads everything back.
- The new identities are necessary: with the same ones on two disks, macOS takes one for the other. Apple's `apfs.util -s` stopped after 4 of the 6 volumes and still reported success, so there is a tool of our own, by Apple's published description of the format. A full `fsck_apfs` found nothing wrong afterwards.
- [host] 162 cases on the model, which keeps its own record of the sectors that are ours and fails at the first write outside. The QEMU test with the memory protection unit now writes, too.
- [host] **The whole way was gone in QEMU.** A real macOS ran the installation in an emulator, wrote 3 GB and read it back; a write to a Windows partition, tried on purpose, was refused. Another run had the emulated internal disk alone: the desktop came up, a file was written, the system was shut down normally, and the file system was clean afterwards. In both, not a byte of Windows' part had changed. The menu, the firmware's entry and going on to Windows when the menu is broken were tried as well; "Windows" was a small program in its place.
- [host] One of the starts from the emulated internal disk ended in a kernel panic: a timeout of the lock for memory pages, while three emulators ran at once. It did not come back when it ran alone.

**Not known:** how fast it writes on the Surface; whether the firmware starts from the entry we make; whether the desktop comes up with nothing in the USB ports. Sleep still does not work.

## 27.3-0.1.5 (2026-12-30)

Ran on the Surface once, with the desktop as usual. **The internal SSD can be used to read.**

- [measured] The list of disks has the internal disk and its four partitions, all marked as read-only. macOS mounted the Windows partition by itself, read-only, and its files can be opened.
- [measured] Large files read for the first time came at 950 to 992 MB/s. Six programs of Windows were compared with the checksums they carry, and all were right. There were no read errors.
- [measured] The disk was ready 9.1 seconds after the start, and Wi-Fi was on the network at 9.8 seconds, in the order that was wanted.
- **Correction:** what is said below about BitLocker is wrong. The Windows partition of this machine is not encrypted now.

What follows was written before the test.

The internal SSD is given to the system **to read only**, and it starts before Wi-Fi.

- **macOS can see the internal SSD.** It shows up in Disk Utility as a built-in, write-protected disk with its four Windows partitions. The Windows partition is encrypted with BitLocker, so macOS cannot open what is on it.
- **It still cannot be written to, in three ways.** The system is told that the disk is write-protected; a request that is not one to read is refused before it gets to the disk; and there is no command in the code that writes. The tests check all three.
- **The disk first, then Wi-Fi.** Until now the disk waited until Wi-Fi had its table for the memory. Now the disk starts as soon as the T5's data volume is mounted, and Wi-Fi waits until the disk has its table, for 3 seconds at most. Starting from the internal disk one day needs this order too.
- **Neither depends on the other's place any more.** Both tables are made through one command queue. One shared record looks after it now: only one of the two uses it at a time, and the later one knows where the queue was left. If the disk fails or is not found, Wi-Fi starts as usual.
- One piece is read at a time, 128 KiB at most, into a fixed buffer and copied to the system from there. The disk can still reach only this small piece of memory. This follows Guoguang's `X1ENVMeBlock.cpp` (eaa3489, MIT), without the part that writes.
- Before the machine is switched off, the disk is told to shut down normally.
- The safeguard stays: if a step of the start restarts the machine, or something goes wrong within 20 seconds after the system has got the disk, the next start skips it.
- [host] The QEMU test has grown: the same code read more than 4,000 sectors, 1 to 256 at a time, the last one of the disk among them, and every byte was right. It passes with Wi-Fi's table made before and after the disk's.
- [host] 148 cases on the model. The places of the driver's virtual functions were compared one by one with the system's storage framework.
- A fault of the build script is fixed: when a version was compiled again, the folder to be written to the disk was not updated. For that reason 27.3-0.1.4 went to the T5 with the kernel of its first compilation, a few lines behind the final source and the same in function.

**Not known:** how fast it reads on the Surface, and whether Disk Utility shows it correctly. Why the desktop did not come up in the first start of the last version has not been looked into.

## 27.3-0.1.4 (2026-12-30)

Started twice on the Surface. **Both times the internal SSD was read and the machine did not restart. But the first time the desktop did not come up, and the cause is not known yet; the second start was normal.**

- [measured] All ten steps were done: model, size (512.1 GB) and four Windows partitions, both checksums right, 1.1 seconds in all. No access was refused, and Wi-Fi worked as before afterwards.
- [measured] There is no free space on the disk. For two systems the Windows partition has to be made smaller first.
- The restart of the last version did come from the disk reaching the memory: with a table of its own, the same actions no longer restart the machine.
- [measured] The first start stood still at the text screen. The logging service of macOS stopped 33.9 seconds after the start, and one service after the other stopped responding. The disk's driver only begins at 60 seconds.
- [measured] Of the several dozen system logs kept on the T5, this is the only one that ends like that. The USB devices were exactly those of the last normal start.
- **Not known:** why the logging service stopped, and how often it happens.

What follows was written before the test.

A second try to read the internal SSD, **still only reading, nothing is written to it**. In the last version the machine restarted when the disk was to reach the memory for the first time. This one first gives the disk a table of its own for what it may reach.

- **The disk has its own table.** It allows one piece of memory of 36 KiB and nothing else. What is not allowed is refused at once and no longer held until somebody deals with it. This is how Wi-Fi has worked from the beginning. Nothing changes for other PCIe devices.
- **One command queue is shared with Wi-Fi.** Both tables take effect through it. The disk waits until Wi-Fi is done with it, and the Wi-Fi driver now goes on from where the queue really stands.
- **Finer notes.** Ten steps instead of three, each written to the T5 before it is taken. What is known by then is also written before the disk may reach the memory. Should the machine restart again, the notes say at which action, and the next start skips the disk as before.
- While it waits for the disk's answer, the driver only looks at the memory and no longer reads the disk's registers over and over. It also makes sure that the disk sends no interrupts.
- [host] **The same code read an emulated NVMe disk in QEMU**, through QEMU's memory protection: model, size and four partitions, and the disk was not written. Sent outside its buffer on purpose, the disk was refused and that was recorded. This test is now part of the release checks.
- [host] The tests on the model grew to 144 cases. All 45 errors made on purpose were found, and the existing Wi-Fi tests pass.

**Not known:** whether the table was the cause of the restart. QEMU does not support the firmware's setting that holds an access, so it could not be reproduced. If the cause is another one, the notes will say at which action.

## 27.3-0.1.3 (2026-12-30)

Ran on the Surface once. **The internal SSD was found but not read: about a minute after the start, when the disk was to reach the memory for the first time, the machine restarted.** Later starts of this version skip the disk and can be used normally.

- [measured] The firmware has the disk on PCIe segment 5, as expected. Power, clocks and link were fine, and the disk's configuration and the controller's registers could be read.
- [measured] It ended in the third step of the notes: starting the disk's controller again and sending the first request for information.
- [measured] The firmware has one setting for the memory accesses of all PCIe devices. It says that an access that is not allowed is to be held until somebody deals with it, not refused.
- [inferred] That table does not allow our memory. The disk's access was held, nobody dealt with it, the PCIe port got stuck and the machine was reset. The notes are too coarse to prove it.
- This setting was already on record from the work on Wi-Fi and was not looked at closely for this version. That was an oversight.
- The next version gives the disk a table of its own, as Wi-Fi has: it allows one small piece of memory, and what is not allowed is refused, not held.
- No command that writes was ever sent to the disk.

What follows was written before the test.

macOS talks to the internal SSD for the first time, **only to read, and writes nothing to it**. This is to find out whether it can be reached at all, on the way to starting without the T5.

- **The internal SSD is identified.** Once the desktop is up, at least a minute after the start, a new driver reads the disk's model, its size and its list of partitions, and puts them into the `surface-devices` journal. The disk does not appear in the Finder or in Disk Utility.
- **There is no command in the code that writes to the disk.** Only four can be sent: ask for information, set up the two halves of a queue, and read. Anything else is refused before it is sent, and a test checks that.
- **The loader asks the firmware where the disk is.** [measured] The Surface's firmware tables have it on PCIe segment 5. If the firmware names another segment, this version only notes it and leaves the disk alone.
- **It looks first, and touches afterwards.** This PCIe port is only used if its power and clocks are on, and the disk only if the link is up. Before each step a note goes to the T5: if one of them restarts the machine, the next start skips it and the journal says which step it was.
- At the end the disk is told to shut down normally, and may not reach the memory any more.
- The serial number and the partitions' unique numbers are not in the journal.
- The driver is based on Guoguang's read-only probe `X1ENVMeProbe.cpp` (eaa3489, MIT). It was written for the Yoga, with other addresses and without memory protection in between, so those parts are new.
- **The test tools that 27.3-0.1.1 added to find the restarts are gone:** the program SurfacePower, and the way to hold the processor's clock down for a while. The power chip's record is still read.
- A fix to a test comes back from the TurnipMetal fork. It only concerns tests.
- [host] 101 cases on a model of the PCIe port, the memory protection and the disk, among them no power, no link, commands that fail or are never answered, and damaged partition tables. All 37 errors made on purpose were found. Writing the test also turned up an error in the driver that would have crashed the kernel; it is fixed.

**Not known:** whether the disk can reach the system's memory directly. It shares one memory protection unit with Wi-Fi, and the firmware's table of what it may reach is in protected memory that cannot be read, so it has to be tried. If it is refused, the journal says so, and the next version needs a table of its own for the disk, as Wi-Fi has.

## 27.3-0.1.2 (2026-12-30)

Ran on the Surface once, for about 5 minutes and 40 seconds, and was shut down normally. **The sudden restarts are gone.**

- [measured] In the order that failed the last time, web pages in Safari and then SurfaceTurnip, the machine did not restart. Both runs passed 360 cases and failed none, with the GPU at 1350 MHz.
- [measured] In the second run, while the GPU was kept busy, a frame of the desktop waited for 1.78 seconds and was then shown as usual. Before, 1 second of waiting led to the crash, so the failing situation really was tested.
- [measured] SurfaceDrag twice: 119.5 FPS on average with a 1% low of 87.7, then 119.7 FPS with a 1% low of 106.2 and no missed frame.
- The instruction that was replaced has not run on the Surface itself yet: the GPU is no longer mistaken for broken, so it is only needed when the GPU really fails or the screen is rotated or switched off.
- [measured] The power chip's record is erased at every shutdown. It only survives a reset that goes straight into the next start.

What follows was written before the test.

Repairs the sudden restarts. The cause is under 27.3-0.1.1.

- **The instruction that crashed the kernel is replaced.** When the display driver changes from the GPU's pictures to the CPU's, it discards the cache of memory that may only be read, and it did so with an instruction that needs the right to write. It now uses one that does not. [code] A comment in the source of the macOS kernel says the same of `dc ivac`; the kernel has no way back from this fault and crashes.
- **A busy GPU is no longer taken for a broken one.** While another program keeps the GPU busy, new pictures of the desktop wait until it is done, where they gave up after 1 second before. Whether the GPU really hangs is decided by the GPU's own driver, after 30 seconds at most. [code] In Guoguang's display driver and in the hardware driver that goes with TurnipMetal, a picture that does not come in time only counts as late.
- **A kernel crash can now be told from a loss of power.** On a kernel crash the picture stands still for about 10 seconds before the restart; without power the screen goes black at once. This is the boot argument `x1e-panic-wait` that Guoguang's kernel already has.
- [host] New tests: the GPU busy for two seconds while the desktop changes three times, the screen rotated and switched off, and a shutdown while the GPU never answers. Until now an empty function stood in for the faulty step in these tests, so nobody noticed it. All 7 errors made on purpose were found.
- The GPU's frequency stays as it was, up to 1350 MHz.

**Not known yet:** whether this mistake was behind all three restarts. The same steps on the Surface have to confirm it.

**Still there:** the GPU has only one command ring, so while a very heavy task keeps it busy the desktop stands still until that is done.

## 27.3-0.1.1 (2026-12-30)

Ran on the Surface once, for about six and a half minutes. None of the four full-load groups reset it. SurfaceTurnip, run after looking at web pages with video in Safari, restarted the machine. **The cause is found: a mistake in the display driver, not the power supply and not 1350 MHz.**

- [measured] All 16 runs of SurfacePower were fine. In 12 of them the GPU was fully busy at 1350 MHz for about 1.8 seconds, in 6 of those with all 12 processor cores fully busy too. The disks had no errors and no USB device went away. **So it is neither the total power nor the T5.**
- [measured] The records of all versions together: at 1350 MHz this test case restarted the machine all 3 times that web pages had been looked at before, and none of the 14 times without. The user found this lead.
- [code] While one program keeps the GPU busy, the desktop can queue two frames. The third waits for 1 second, and then the display driver wrongly takes the GPU for broken and has the CPU show the picture.
- [code] For that change it first discards the cache of a piece of memory, with an instruction (`dc ivac`) that needs the right to write, and that memory is mapped read-only. [measured, on the Mac's ARM processor] This raises a permission fault. In the kernel that is a crash, and on a crash this machine restarts at once and leaves no record.
- [host] Reproduced with the driver's code as it is: two frames are fine, and the third gets to the faulty step after 1000 milliseconds. [measured] No record was found in the Surface's earlier logs of that step ever having run.
- [inferred] After web pages the desktop changes more, so a third frame is more likely. All three restarts fit, but none left a direct record. The Surface has to confirm it once this is repaired.
- **Rotating the screen or switching it off can get to the same step.**
- **Correction.** The inferences in 27.3-0.0.22 to 27.3-0.1.0 about too much current, and about clock gating having cured the resets, do not hold.
- [measured] The power chip's record can be read, on the two pages expected. It held this start only: the machine had been without any power before, and the older record was gone.
- [measured] SurfaceDrag twice: 119.7 FPS on average with a 1% low of 101.1, then 116.8 and 58.5.

What follows was written before the test.

A version that looks for the cause of the resets. When the GPU is fully loaded the machine resets; the chip's total power, too much current on the GPU's own supply, or the T5 it starts from dropping out could each be behind it. This version repairs nothing and only tells them apart. It does not limit the frequency either.

- **The power management chip's own record is read.** This chip (PMK8850) notes the reason of every power-on, power-off and reset, and keeps it without power. It is only read, once in a start, into the `surface-devices` journal, and the new tool [`power_report.py`](../../diagnostics/power_report.py) puts it into words. [upstream docs] Addresses and method come from Linux's `spmi-pmic-arb.c` and `glymur.dtsi`, the format from Qualcomm's `pmic-pon-log.c`; [measured] the Surface's own firmware table has the same address. On which page this chip keeps the record has to be seen on the device, so the 16 pages around it are read.
- **A new program, SurfacePower.** It repeats the two seconds of full GPU load that reset the machine in four surroundings: with the processors held at their lowest, with the processors alone fully busy, with the processors busy and the T5 read and written, and with processors and GPU both fully busy. Each run is on the disk before it begins, with the battery's voltage and current, the disks' errors and retries, and whether a USB device has gone. Opened again after a reset it goes on with the next surroundings, so there is one reset in each at most.
- **The processors can be held low for a moment**, for that test alone and for 20 seconds at most.
- **The GPU's highest frequency as the chip states it** (`rated`) is read into the GPU's journal.
- **Marks for the next start are written more firmly.** One written just before a sudden reset could be lost; now the disk has to have finished it.
- [host] The power bus, holding the processors and the order of the runs have tests, and the program ran through once on a Mac.

**The screen may go black and the machine restart during the test. That is part of it.**

## 27.3-0.1.0 (2026-12-30)

Ran on the Surface once. The desktop was fine, but the machine reset when SurfaceTurnip fully loaded the GPU. **Until this is fixed, do not run SurfaceTurnip, games or anything else that keeps the GPU fully busy with 27.3-0.0.22, 27.3-0.0.23 or this version.**

- [measured] The reset came at the same place as with 27.3-0.0.22: in the test case that keeps all of the GPU's shaders busy for about 2 seconds. The GPU ran at 1350 MHz and about 39 °C, the charger was connected, and the journal has no GPU error.
- [measured] That case passed all three times at 572 MHz. At 1350 MHz it reset the machine two times out of three.
- **Correction.** 27.3-0.0.23 passed it once, and I took 1350 MHz as proven and clock gating as the fix. This time the gating was on and the machine reset all the same, so that inference does not hold.
- [upstream docs] 1350 MHz is the limit Qualcomm states for this chip, so it is not overclocked. For the larger chip of the family Linux turns on current limits in hardware, so that peak current stays within what the supply is specified for. It has no values for this chip.
- [inferred, disproved by 27.3-0.1.1] Without such limits the peak current at 1350 MHz under full load sometimes exceeds the supply, whose controller resets the machine. The machine leaves no reason for a reset, so there is no direct evidence yet.
- [measured] The steps and checks of the GPU's start are those of 27.3-0.0.23, and the 1737 frames before the reset had no error.
- This version took over the record that 1350 MHz had passed, so it does not step down by itself after the reset. That was an oversight and changes in the next version.

What follows was written before the test.

A version that tidies up the code. [inferred] The desktop should look the same as with 27.3-0.0.23: the steps of the GPU's start, its registers, its frequencies and the commands that copy the picture have not changed.

- **The old GPU routes have moved to [`deprecated/gpu/`](../../deprecated/gpu/README.en.md).** That is the first route with commands of our own and the one that translated Metal to Vulkan, with the figures of each route and why it was dropped. The last commit that builds them is `7eb78fe`.
- **What the kernel had for them alone is gone too.** The main parts of the GPU driver shrink from about 6000 lines to about 2500, and the start takes about 44 MiB less memory. [host] What is left is covered by a rewritten test on a model of the hardware: 102 failures, 13 ways the hardware may answer and 33 kinds of startup data that do not match; all 14 errors made on purpose were found.
- **The boot argument `m7-native` is no longer used.** It chose between the old routes.
- **The two old graphics plug-ins and SurfaceNative are no longer installed.** Those that earlier versions left on the T5 stay there; nothing loads them.
- **A root command line left on the T5 is removed** (`/Library/LaunchDaemons/xnulinux.shell.plist`). It dates from early debugging: it ran a command line as root on the screen's console from the start on, and made every shutdown wait about 2 seconds longer. The file is backed up before the disk is written.
- **The frequency record of 27.3-0.0.23 carries over.** 1350 MHz has passed under full load and is not tried again.
- **The startup timeline has two entries back**: when the GPU is ready, and when the first program opens it. They had been missing since 27.3-0.0.17.
- **The README is rewritten** and covers the GPU routes, performance and known problems.

**Known problems, not part of this version:** it does not come back from sleep, which waits until the other hardware works; and the GPU can use only one command ring, since switching between rings sets 41 registers to 0 for a reason we do not know. That is left for later.

## 27.3-0.0.23 (2026-12-29)

It ran on the Surface once, for about four and a half minutes, without a reset, and was shut down as usual. The user found that it "no longer freezes and is quite smooth".

- [Measured] The case with the full load that reset 27.3-0.0.22 passes, with 2 seconds of full load at 1350 MHz without a pause. All 360 cases pass, and 1350 MHz is proven by the new rule.
- [Measured] The clock gating is on, and the GPU got to 43.0 °C at most; in 27.3-0.0.22 it was 46.1 °C.
- [inferred, disproved by 27.3-0.1.1] That supports the view that the reset came from too much power without the clock gating. This version also added three votes for the CX rail, and the two were not tested apart.
- [Measured] Dragging a window (120 Hz, moved by itself for 15 seconds): 119.5 frames a second on average, P95 8.7 ms, P99 9.4 ms, 1% low 92.9 frames, 0.17% missed. All of tier B is met, and tier A lacks only the 1% low, which should be 100. When dragged by hand, the screen changed 118.6 times a second.
- [Measured] When SurfaceTurnip began its cases, 5 frames of the desktop took more than 50 ms. [Inferred] All work of the GPU waits in one ring, so a program in the background can hold up the desktop.
- One more frame took 77 ms, for a reason not known.

What follows was written before that.

For the reset of 27.3-0.0.22 under full load, and after comparing our start of the GPU with mainline Linux item by item.

- **The hardware's clock gating is on.** Blocks of the GPU without work no longer get a clock, with the settings that Linux has for this GPU. It was never switched on before. [Inferred] That lowers the power at the same frequency; whether it cures the reset, only the Surface can tell.
- **A frequency counts as proven only after a full load.** Until now only the time at a row counted. Now the GPU has to be busy there for 20 seconds, at least 0.8 of them without a pause.
- **One row down after a reset.** 1350 MHz is used from the start. If the machine freezes or resets before it is proven, the next start uses 1185 MHz, then 1070 MHz, down to a row that holds. Until then, shut down from the menu: holding the power button counts as a freeze, too.
- **The GPU's firmware gets all four votes for the CX rail.** Until now it got only the first. [Inferred] How the firmware uses the other three is not documented; this only does as Linux does.

**What was compared.** [Upstream docs] The 190 commits to mainline Linux's Adreno driver from November 2025 to December 2026 (all by title, 30 of them read in full), the initialization in `a8xx_gpu.c`, this GPU's register lists, the frequency table and how the votes for the power rails are made; and the commits to Mesa and to the two upstream repositories after the ones we build.

- 112 registers were compared. Apart from the above, only what we leave out on purpose differs: the command processor's privileged access and protected ranges, interrupts (we poll) and performance counters.
- No difference in the votes for the rails, the frequency table, the bandwidth table, the adaptive clock, the GMEM's size and the temperature limits. Our temperature limits are stricter than Linux's.
- The two upstream repositories have nothing newer. Mesa is 6 days ahead, with one fix that concerns us, for a kind of batched drawing; it comes with the next update of upstream.

[Host] There are tests for the order of the writes for the clock gating, for the votes and for the new rule; all 16 mistakes made on purpose were found.

## 27.3-0.0.22 (2026-12-29)

It ran on the Surface once. The desktop works, but when a test program kept the whole GPU busy, the machine went black and restarted. **Until that is fixed, do not run SurfaceTurnip, games or anything else that keeps the GPU fully busy for long on this version.**

- [Measured] The reset came during `commands.a-dispatch-of-two-seconds`, which keeps all of the GPU's shaders busy without a break. The 50 cases before it passed. The GPU was at 1350 MHz and about 45 °C, on external power. The same case passes in 27.3-0.0.19 to 27.3-0.0.21, which stay at 572 MHz. The journal has no GPU error.
- [inferred, disproved by 27.3-0.1.1] At 1350 MHz under full load the current is too high, and the protection of the power supply resets the machine. The machine left no reason for the reset, so this is not proven directly.
- [Code] The comparison with Linux showed that we have never switched on the GPU's hardware clock gating: blocks without work kept running, and the same frequency took more power. See 27.3-0.0.23.
- [Upstream docs] Linux also has current limits (CLX, IFF, PCLX), but only for the larger X2-85 with 4 slices. It has none for the X2-85 of this machine, with 3 slices (Mahua), and no values for it have been published. So that is not something we left out.
- [Measured] The clock itself works: 310 MHz at rest, 1350 MHz with work, and the firmware refused nothing.
- [Measured] Of the desktop's 6463 frames only 1 was copied by the CPU; no flip failed and there was no page fault. A frame takes 2.05 milliseconds on average from being given to the GPU to the end of its copy.
- [Measured] 3 frames took more than 50 milliseconds. The longest, 95 milliseconds, waited while mediaanalysisd had the GPU in the background.
- SurfaceDrag was not run this time, so the frames a second of a drag are still not measured.

What follows was written before that.

The GPU's clock follows its load and temperature again, and the ground is laid for measuring frames a second.

- **The clock follows the load.** From 27.3-0.0.16 to 27.3-0.0.21 the GPU stayed at 572 MHz. Now it goes to the highest row when there is work and comes down after 1.5 seconds of rest, to 310 MHz at the lowest. The rules, the temperature limits and the proving row by row are the code of the route of 27.3-0.0.15; the time the GPU has worked now comes from the new GPU core.
- **Up to 1350 MHz.** [Measured] 27.3-0.0.5 to 27.3-0.0.11 ran at 1350 MHz. The notes after that are of no use: first a shader's fault was blamed on the clock, and then nothing wrote them any more, so this version goes by the note of 27.3-0.0.11. The GPU has another driver now, so 1350 MHz counts as proven only after a minute of use; if the machine freezes before that, the next start goes up to 1185 MHz at most.
- **The temperature limits are the same.** No 1350 MHz above 66 °C, lower rows the hotter it is, and 572 MHz where the temperature cannot be read.
- **Long pauses are written down.** When a frame takes more than 50 milliseconds from being given to the GPU to the end of its copy, the journal says which program had the GPU, and how many jobs were on the rings and in the line. Waits of the display's driver, such as for the panel, are written down from 20 milliseconds on.
- **SurfaceDrag can measure the frames of the new route.** [Inferred] The times of the flips that it reads are now written by the new route, and the interface is the same, but that has not been tried on the Surface.

[Host] The clock's code has run on stand-ins: load, temperature, the two old notes, a hang, a reset, a refusal by the firmware, no temperature, a page fault of a program at the moment of a change; the tests found all 17 mistakes that were made on purpose. The time worked was checked on the host model of the GPU core.

## 27.3-0.0.21 (2026-12-29)

Run on the Surface once, for about three minutes, without a reset or a hang. To the user it feels very smooth.

- [measured] The desktop had 4036 frames; the GPU copied 4033 of them and the CPU 3. No flip failed, and the GPU had no page fault.
- [measured] The display's driver spends 1.4 milliseconds on a frame, where 27.3-0.0.20 spent 135. From being asked for a copy to its end the GPU takes 4.0 milliseconds, which includes waiting for the frame to be drawn; at 120 Hz there are 8.3 for each frame.
- [measured] In the minute of dragging windows and opening Safari 3161 frames reached the screen, and 2569 of them were ready before the frame ahead of them had been shown and had to wait their turn.
- [inferred] So while something moves without a break, the 120 Hz of the screen set the pace most of the time, not the GPU. The exact number of frames a second was not measured.
- [measured] Twice there was a wait of about 0.1 seconds in that minute; the journal does not say why.
- [measured] All 360 cases pass, 26 of them skipped as not supported.
- [measured] Apart from the test program's, the system's log has three refusals of the new driver: two for a heap with too little room left and one for a buffer of no length. [inferred] Programs usually do such a thing in another way then; nothing wrong was seen on the screen.

What follows was written before the run.

What made 27.3-0.0.20 slow is gone: the CPU no longer copies the picture to the screen.

- **The GPU copies, the display controller changes over.** The GPU copies a frame that WindowServer has finished to the one of two screen buffers that is not being shown, and the display controller changes to it between two refreshes, so nothing tears. The CPU has no part in it and does not wait. The changing over and the queueing are the same code as on the route of 27.3-0.0.15; what is new is submitting that copy on the new route.
- **The GPU's core keeps the order.** The copy comes behind the commands that draw the frame and before any that draw to the same picture later, so what reaches the screen is always one whole frame.
- **The pointer has a layer of its own.** Once the screen is lit, the display controller lays the pointer over the picture, and moving it does not redraw the desktop.
- **The CPU's copy is the way back, and reads through the caches.** The first frame after the start, a rotated screen, and frames the GPU cannot copy are still the CPU's. The reads used to bypass the caches, which took 132 milliseconds a frame.
- **Records.** The journal has how many frames the GPU copied, how many reached the screen, how long a copy takes and how long the display's driver waited.

**Checked on a Mac**

- [measured] The commands of the copy are word for word those the old route has used on the Surface, without the ones that record the time.
- [measured] On the model of the command processor a copy was submitted while the GPU was busy, and the next frame was drawn to the same picture right after it: what reached the screen was the earlier frame every time. With each of six key points taken out, the tests fail.
- [measured] The tests of the display's side cover the two buffers in turn, a frame that comes too early and waits, a picture the GPU does not know that goes to the CPU and back, and a GPU that is lost during a copy, after which the CPU goes on.

**Not known**

- How many frames a second the Surface reaches. The GPU stays at 572 MHz.
- Whether reading WindowServer's pictures through the caches always shows what the GPU wrote last on the Surface; this matters only for the frames the CPU copies.

## 27.3-0.0.20 (2026-12-29)

Run on the Surface once, for about four minutes, without a reset or a hang.

- [measured] The desktop is drawn by the GPU's new route: WindowServer, the Dock, Finder and others opened the new driver, and the GPU had no page fault. (Correction: this said that the system's log has no error of the new driver. Apart from the test program's there were four refusals, of the same kinds as with 27.3-0.0.21.)
- [measured] All 360 cases pass, 26 of them skipped as not supported. The two about sparse textures that failed with the version before pass as well.
- [measured] **It is slow: about 135 milliseconds a frame, or 7 frames a second.** About 2 of them are spent waiting for the GPU; nearly all the rest is the CPU copying the picture to the screen.
- [inferred] The copy is slow because WindowServer's pictures are in memory that bypasses the CPU's caches, which is read at some 170 MB a second. Upstream's display driver has notes on the same problem and later let the display controller read the pictures itself.

What follows was written before the run.

The first version whose desktop is drawn by the GPU's new route (TurnipMetal). From 27.3-0.0.16 to 27.3-0.0.19 only the test program used it, and the CPU drew the desktop.

- **The new driver for the desktop and the programs.** The accelerator now names TurnipMetal's driver, which is installed in `/Library/GPUBundles` with the version in its name. The system's compiler service may load code from `/System/Library` only, so the same driver is in `/System/Library/Caches` as well, for compiling shaders.
- **Waiting for the GPU to be ready.** WindowServer asks for a GPU once. While the GPU is starting, a program that opens it waits, until 60 seconds after power-on at most.
- **Waiting for the picture.** WindowServer hands a frame to the display's driver when its commands are submitted, and the GPU may not have drawn it yet. The display's driver now waits until the GPU has written the frame, and reads it then.
- **Pictures in plain rows.** Upstream's are compressed (UBWC) and read by the display controller itself. Our display driver does not know that format yet; the CPU still copies each frame to the screen.
- **Sparse textures.** What is written where there is no memory is now dropped by the SMMU, where each such write was a page fault. Linux sets this chip up in the same way.
- **No desktop without the GPU.** If the new route does not start, the CPU no longer takes over.

**Checked on a Mac**

- [measured] Thirteen ways the GPU's start can go, the tests of upstream's core and our full regression pass, an SMMU that cannot drop writes among them.
- [measured] There are tests for what the display's driver counts and for the order in which the accelerator is opened. The desktop itself cannot be tried on a Mac.

**Not known**

- Whether WindowServer draws a complete desktop with this driver.
- How smooth it is. The GPU stays at 572 MHz whatever its load, and the CPU copies each frame, so a moving window may show tearing.
- All programs share one command ring, first come, first served: a heavy one slows the desktop down.

## 27.3-0.0.19 (2026-12-29)

Run on the Surface once, for about seven minutes, without a reset or a hang.

- [measured] The GPU's new route draws correctly: of 360 cases 358 pass and 2 fail. With the version before, 144 passed.
- Of the 358, 26 were skipped as not supported: 25 need ray tracing and one a vertex format there is not. 332 had their results looked at.
- [measured] Filling the list in earlier did not help: behind a switch of command rings everything drawn is still 0. Once the CPU had written the registers back and there were no more switches, the checks were right. All cases ran on the first ring.
- [measured] The 41 registers lost by a switch are all in the 3D part of the GPU (geometry, raster, colour and the shaders' dispatch), and all became 0; those of the caches, the textures and the command processor itself were kept. One of them is 0x8e09, which says how much of the GMEM the render backend may use.
- [inferred] That 0x8e09 became 0 is very likely why everything drawn was 0: the colour cache is in the GMEM.
- The two that fail (`sparse.lost`, `sparse.asked`) are about sparse textures: what is written where there is no memory has to be dropped. The SMMU can do that, and Linux has it on for this chip; we have not.

**Correction**

- Both inferences of 27.3-0.0.18 were wrong. What is lost is not "the second part of the list" but the registers of the 3D part, in the second and the third; and the cause is not that the list was filled in too late. Why the command processor does not write them back is not known.

What follows was written before the run.

As with the two versions before, every start takes the GPU's new route and the desktop is drawn by the CPU. It is for testing only; for ordinary use take 27.3-0.0.15.

- **The list first, then the command processor.** After a switch of command rings the command processor is to write a number of registers again, from a list. We used to fill that list in after it had been initialised; now we do so before. Once the GPU is out of the mode it starts in, the registers are read again and the list gets their values.
- **A way without switches.** If the checks at the start find that drawing is still wrong after a switch, the CPU writes the lost registers back, the check runs once more, and from then on every job goes on the first ring, in the order they come, with no switch at all. The desktop's jobs can then not interrupt a program's; in these versions the desktop is drawn by the CPU, so nothing is lost. A job counts as hung there when none has ended for 30 seconds.
- **Two ways around that did not help are gone.** 27.3-0.0.18 tried to do without saving and restoring the GMEM, and with an empty list; neither helped.
- **Records.** The journal now lists every register that a switch changed, where it had the first only. If the last line on the screen says `one ring`, the way without switches was taken.

**Checked on a Mac**

- [measured] The model of the command processor now loses the registers as the Surface did with 27.3-0.0.18: in the old order the test fails, in the new one all checks are right.
- [measured] Five faults were put into the model one at a time. The checks named the right state each time, and the three that a switch causes led to the way without switches. With each of eight changes of this version taken back, the tests fail.
- [measured] On one ring only, 23 of the 34 groups of upstream's core test pass. The other 11 look at switches, at the order of jobs that interrupt each other, and at the recovery after a hang; there are none of the first two in that state, and the Surface has never had the third.

**Not known**

- Whether the command processor puts the registers back on the Surface once the list is there in time.
- Whether the registers of the list can be read in the mode the GPU starts in. Some of them have only been read out of it.
- Which cases still fail once the colours are right.

## 27.3-0.0.18 (2026-12-29)

Run on the Surface once, for about nine minutes, without a reset or a hang.

- [measured] The shader compiler loads, and shaders compile and run. Of 360 cases 144 pass and 216 fail; 53 passed with the version before. Nearly all compute cases are right.
- [measured] Whatever is drawn is still 0. The checks at the start show where that begins: the three before the first switch of command rings are right, the six behind it are wrong, and neither way around helped.
- [measured] After the switches 41 registers of the list had other values, the first of them 0 instead of 0x80.
- [inferred, shown wrong by 27.3-0.0.19] What is lost is the second part of the list, which the command processor is to write again after a switch. 39 registers of that part were written with something other than 0 and two more may hold something, which fits the count; with the third part lost as well it would be over 80.
- [inferred, shown wrong by 27.3-0.0.19] The cause is that the list is filled in too late. We do so after the command processor has been initialised, so it found an empty one. For the GPUs of the generation before, Linux fills it in first; upstream's tablet initialises again at each wake, when the list is there. We initialise once.

What follows was written before the run.

As with 27.3-0.0.17, every start takes the GPU's new route and the desktop is drawn by the CPU. It is for testing only; for ordinary use take 27.3-0.0.15.

- **The path of the shader compiler.** The system's compiler framework goes by how the path of a compiler begins, and the sandbox by where the file really is. The driver now gives the path as `/System/Library/Extensions/../Caches/…`, which satisfies both. The driver bundle stays where it was; the system volume and the security settings are untouched.
- **Checks at the start.** Fills and copies wrote 0 in 27.3-0.0.17. The start now does a fill on two pages and a copy, in six states one after the other: before and after the switch of rings is set up, behind the first switch to another ring, in the form of a program's submission, and back again. The results go to the journal, and the screen shows how many were right.
- **A way around, if there is one.** If the switch of rings is what does it, two more ways are tried: without saving and restoring the GMEM, or without the command processor writing registers back. The one that draws correctly is kept; if neither does, it stays as Linux has it.
- **Six registers more.** Linux writes them for this GPU and we never did: the stream numbers of LPAC, the bus's priorities, the delay of a clock gate, and three switches of the performance counters.

**Checked on a Mac**

- [measured] Calling the loading function of macOS 27.2 directly: the old path ends the process, as on the Surface; the new one loads the compiler. Its check of trust was answered as the Surface's settings would.
- [measured] The sandbox goes by where the file really is, however the path is written.
- [measured] The checks run on a model of the command processor. Four faults that turn a fill into 0 were put into it one at a time; the checks named the right state each time, and got around the two that can be got around.

**Not known**

- Why fills and copies write 0. This version is made to find that out and may not fix it.
- Whether shaders compile and run correctly on the Surface once the service has loaded the compiler.

## 27.3-0.0.17 (2026-12-29)

Run on the Surface once, for about nine minutes.

- [measured] The new route starts: 13 steps in 0.35 seconds, and the GPU then ran on the four command rings all the time without a reset or a hang.
- [measured] Of 360 cases 53 pass and 307 fail. Most of those that pass do not look at what was drawn, so this does not show that drawing works.
- There are two causes:
  - **Shaders cannot be compiled (about 270).** The system's compiler framework accepts a compiler in `/System/Library/Extensions`, `/System/Library/PrivateFrameworks` or `/Library/GPUBundles` only. Ours is in `/System/Library/Caches`, and the compiler service ends itself each time. When the place was chosen, only the sandbox rules were checked and this was missed.
  - **Fills and copies give 0 (about 30).** The GPU writes to exactly the right place, and what it writes is 0. The cause has not been found.

What follows was written before the run.

Every start takes the GPU's new route (TurnipMetal): there is no switch to set and no second start. The reset of 27.3-0.0.16 on that route is fixed.

This version is for testing, not for ordinary use: the desktop is drawn by the CPU, which is slow, and only the test program SurfaceTurnip uses the GPU. For ordinary use take 27.3-0.0.15.

- **What caused the reset.** Two faults, one leading to the other:
  - The start required each register to read back as it was written. RB_CMP_NC_MODE_CNTL is written with 0x20006 and always reads 6, so the start always ended there with an error. The ordinary route has only ever counted this and gone on.
  - Cleaning up after that error took a lock that had not been made yet. The kernel crashed and the machine reset.
- **The fix.** A register that does not read back is only recorded; once the command processor runs, all are looked at again and written again where needed. A lock that was not made is left alone. The list of registers for a switch of rings holds what was written to this one, not what it read.
- **Records.** Before each step the journal is forced onto the disk, and the screen shows a line `Surface GPU: …`. When 27.3-0.0.16 reset, a journal file made seconds before was not on the disk.
- **No switch any more.** The note and the window that set it in 27.3-0.0.16 are gone. SurfaceTurnip runs the tests as soon as it is opened.

**Checked on a Mac**

- [measured] With either of the two faults put back, the host tests fail. The earlier tests could not see them: on the host a lock worked without being made, and the model's registers always read back right.
- [measured] All host tests on the four rings pass, with three starts that end in an error on the way and are then stopped.

**Not known**

- Whether the later steps of the new route work on the Surface. 27.3-0.0.16 stopped before the command processor was started, so everything it lists as not known still is.

## 27.3-0.0.16 (2026-12-29)

Started twice on the Surface. The ordinary route worked; the start that took the new route reset while the boot text was on the screen, for the reason given under 27.3-0.0.17. What follows was written before.

In ordinary use it is 27.3-0.0.15. It also carries a second route for the GPU, for trials on the device, which is off by default.

- **The other route: TurnipMetal.** [TurnipMetal](https://github.com/yzddmr6/TurnipMetal) (commit 9800a18) is a driver for Adreno GPUs that implements Metal itself, without translating to Vulkan. Its kernel core, and the four command rings of the hardware driver it was written with, [onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) (commit c19de4b), are now linked into the kernel and start behind our own power-up. The chip and the numbers are those of the X2-85.
- **A switch for one start.** A note on the Data volume has the next start take this route, once: the driver cancels the note before it starts anything else. On that start the desktop is drawn by the CPU, and the ordinary GPU service does not open. Without a note the GPU starts as in 27.3-0.0.15.
- **Two ways.** The register for privileged access (CP_APRIV_CNTL) is either left alone, or written before the microcode starts, as Linux does. rc7 wrote it while the microcode ran, and the machine reset.
- **The test program SurfaceTurnip.** Opened on an ordinary start, it sets the switch. Opened on the start that takes the new route, it runs upstream's conformance program (360 cases) and one benchmark, with the driver bundle loaded into those programs alone. Each line of the result goes to `/private/var/tmp` and is on the disk before the next one.
- **Where the driver bundle is.** The driver has the system's shader compiler service load the compiler from the driver bundle, and that service's sandbox lets code be loaded from `/System/Library` only. Upstream puts the bundle into `/System/Library/Extensions` of a system volume of its own making. We leave the system volume alone and use `/System/Library/Caches`, which is on the Data volume.
- **Not done.** No recovery when the GPU hangs. The desktop and other programs do not use this route. The functions for windows are not connected, so the one case that uses a layer is expected to fail.

**Checked on a Mac**

- [measured] The start on a model of the registers: the order of the steps, the SMMU's values, the registers of the four rings, the initialization commands word for word those of 27.3-0.0.15, the list of registers for a switch of rings (84 and 48 pairs, 107 triplets); both ways and four failures pass.
- [measured] Upstream's kernel tests gpu-device and sparse-memory pass on the four rings.
- [measured] With this route compiled into the kernel, every host check of the ordinary route gives the result it gave before.
- [measured] The test program passes on the Mac's own GPU. With our driver bundle it reports that there is no device, as expected on a Mac, which lacks the kernel for it.
- [measured] The sandbox rules of the compiler service in macOS 27.2 let code be loaded from `/System/Library` only (`/Library/GPUBundles` on Apple's internal systems alone); the sandbox knows a file in that directory of the Data volume by the path `/System/Library/Caches/…`.
- [measured] The full regression is as for 27.3-0.0.15: only `installer-test_update` fails, as it did before.
- [inferred] The list of registers for a switch of rings is mainline Linux's three lists for this GPU (chip 0x44060000).

**Not known**

- Whether this route starts on the Surface. None of the following has been done there: a cacheable page table walk of the SMMU; microcode and rings at addresses below the window of the tile memory; a second ring; a switch between rings; the register for privileged access written before the microcode starts.
- Upstream's test programs are arm64e. The programs we have run on the Surface so far were arm64.
- Whether the compiler service on the Surface accepts a compiler in `/System/Library/Caches`.
- Whether the desktop, drawn by the CPU, is right on the start that takes this route. No desktop has been drawn by the CPU since rc17.
- Whether the existing stop sequence works under the new layout of addresses when this route ends.
- On this route the GPU's frequency stays at the row it starts with. On the ordinary route, what kept 27.3-0.0.15 at 572 MHz is unchanged.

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
- A new tool, [`pause_report.py`](../../deprecated/gpu/diagnostics/pause_report.py), lays these records beside each other.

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
