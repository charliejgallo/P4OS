# The Spectrum's ROMs

These are the system ROMs of the ZX Spectrum 48K, 128K, +2 and +2A/+3,
16 KB banks exactly as the machines had them, unmodified:

| File | Machine | SHA-1 |
|---|---|---|
| `48.rom` | 48K | `5ea7c2b824672e914525d1d5c419d71b84a426a2` |
| `128-0.rom`, `128-1.rom` | 128K (the editor and the 48 BASIC) | `4f4b11ec22326280bdb96e3baf9db4b4cb1d02c5`, `80080644289ed93d71a1103992a154cc9802b2fa` |
| `plus2-0.rom`, `plus2-1.rom` | +2 (grey) | `72703f9a3e734f3c23ec34c0727aae4ccbef9a91`, `de8b0d2d0379cfe7c39322a086ca6da68c7f23cb` |
| `plus3-0.rom` .. `plus3-3.rom` | +2A and +3 (version 4.1) | `e319ed08…`, `c9969fc3…`, `22e50c6b…`, `65f031ca…` |

Taken from the Fuse emulator's `roms/` folder, which carries the same
images under the same permission. `../roms.cmake` turns them into C arrays
in the build directory; the app (`spectrum.so`) carries them compiled in.

## Copyright and permission

Copyright Amstrad plc (the Sinclair code bought from Sinclair Research in
1986, and Amstrad's own for the +2, +2A and +3). On 31 August 1999 Cliff
Lawson, for Amstrad, answered on comp.sys.sinclair that Amstrad are happy
for emulator writers to include images of their copyrighted code as long
as the copyright messages are not altered, that nobody should charge for
the ROM code, and that they appreciate a note to this effect:

> Amstrad have kindly given their permission for the redistribution of
> their copyrighted material but retain that copyright.

P4OS follows those terms: the ROMs are unchanged (their copyright
messages on the screen included), the app and the store are free, and
nothing is charged for them. The rights later passed with Amstrad to Sky;
the permission has not been withdrawn, and emulators and distributions
(Fuse, Debian's `spectrum-roms` package) still ship these same files
under it.

These files are the only third-party copyrighted material in the app;
the rest of `apps/spectrum` is P4OS's own code (Apache-2.0), but for
`third/tinfl.*` (miniz's inflate, MIT).
