# What a Voodoo2 answers

`glide2.txt`, `glide3.txt` and `glide21.txt` are what 3dfx's own DLLs answered and drew, asked by [`glideprobe`](../glideprobe.cpp) on Windows 98 with a Voodoo2 (4 MB of frame buffer, 2 MB for each of two TMUs) as 86Box has it: `glide2x.dll` 2.56, `glide3x.dll` 3.03 and `glide.dll` 2.1.1. The calls' answers are the DLLs' own; what is drawn is 86Box's Voodoo2, checked against MAME's and the chip's documentation where they differ.

`same.txt` lists the lines gl2d9 gives too. `tools/runtests.sh` (runs `answers2`, `answers3`, `answers21`) asks them again and compares.

A Voodoo Graphics (one TMU, 2 MB of frame buffer; `glide2x.dll` 2.46) was asked the same and agrees, but for what the second TMU and the memory change. In Glide 3 the Voodoo2 as 86Box has it read back black for the first lines of many sections, where the Voodoo Graphics didn't: `../voodoo1` has its `glide3.txt` and the lines of it that gl2d9 gives too, 222 more (run `answers3v1`).

## What it settled

- **The hardware:** a Voodoo2's DLL reports the type of a Voodoo Graphics (0), for games older than the card; what tells them apart is the revision of the FBI, 0x105. `grSstQueryBoards` fills in the number of boards alone.
- **Opening:** 1 to 3 color buffers and at most one auxiliary buffer; other numbers are refused.
- **Combined alpha:** whole numbers throughout: the factor (255 less it, unless reversed) and one, times the difference, over 256, the fraction dropped. Every combination the probe tries matches.
- **The mipmap level** is the whole part of the LOD, not the nearest level.
- **Trilinear with two TMUs:** the LOD fraction counts the other way on odd levels, and a level a TMU doesn't hold is the next smaller one: one combine blends every pair of levels.
- **Depth as alpha or fog:** the top 8 bits of Z.
- **`GR_STWHINT_W_DIFF_TMU0`:** TMU 0's own 1/w goes to TMU 1 as well, unless that has its own.
- **Clamping in Glide 2:** the third mode, Glide 3's mirroring, wraps.
- **Reading a locked buffer** leaves `writeMode` as the program had it.
- **`grLfbWriteRegion`** to the depth buffer takes 16-bit depth values only.
- **Glide 3:** `grGet` with a wrong length returns 1 and writes nothing; `grGetString` answers `ERROR` to what it doesn't know.

## Where gl2d9 differs, and why

- **Memory:** gl2d9 has more texture memory and every resolution, whatever fits in 4 MB.
- **Precision:** colors are kept in 8 bits a channel and blended in them, not in 5 or 6 bits; so they are a step off here and there, and gradients are finer.
- **Between two mipmap levels:** where the LOD is a whole number but the texels a pixel aren't a power of two, the Voodoo's table of logarithms is a hair low and it keeps the larger level. Which one a graphics card of today takes depends on its own: an Intel UHD 620 the smaller one, as exact arithmetic does.
- **Emulator:** in 86Box a TMU that shows its own texel alone isn't inverted, TMU 1 shows its own texel whatever its combine, NCC table 1 isn't looked at, "minified" and "magnified" filtering are one, 16-bit writes at odd places touch the pixel beside them, and writes through the pixel pipeline take the iterated color's place in the combine. 3dfx's own logo is drawn through the pipeline with the combine set to the texture, which that would leave out: gl2d9 writes the pixel's own color, as MAME does.
- **Colors out of 0 to 255** at a vertex wrap around in the Voodoo2's DLL. gl2d9 clamps them.
- **`grBufferClear` with an alpha buffer** cleared it to the last depth value, not to the alpha given. gl2d9 does what the call says.
- **`grAADrawPolygon` of three vertices** left one edge without antialiasing.
- **Fog tables** with steps of 64 and more between entries, which Glide's documentation rules out, come out differently.
- **Not there:** the pixel counters, 3dfx's logo, and Glide 3's `CHROMARANGE` and `TEXCHROMA` extensions.
