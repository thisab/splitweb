Splitweb @VERSION@ for Windows 9x (experimental preview)
=======================================================

Splitweb shows web pages on old computers. A Splitweb server on a modern machine runs the
browser and sends each page as a display description; this program (SPLITWEB.EXE) draws it,
scrolls it and follows links locally.

Requirements
------------
Server      A Splitweb server speaking protocol 0.5, the version of this program. Server
            and program must use exactly the same protocol version.
Display     256 colours or more (8, 15, 16, 24 or 32 bits per pixel) at 640x480 or
            larger. Below 256 colours the program warns and shows "Unsupported display";
            pages may then show incorrect colours.
Computer    Designed for a 486DX (with its maths coprocessor) or later and Windows 95,
            98 or ME. Not all of these are tested; see below.

Tested and untested
-------------------
This program was tested on one machine: a Pentium MMX 233 with 64 MB of memory and
Windows 98, at 1024x768 with 16-bit colour and at 640x480 with 16-bit colour and with 256
colours; in a 16-colour mode it showed its warning. Earlier development versions also ran
at 8, 24 and 32 bits per pixel, at 800x600, on a Pentium III 933, and with 32 MB of memory.
Not tested: Windows 95, Windows ME, a 486, processors without MMX, 16 MB of memory, 15-bit
colour, other display drivers and other resolutions.

Starting
--------
1. Start a Splitweb server of the same protocol version on another machine of your
   isolated network, with its unencrypted channel enabled (--plaintext).
2. Edit SPLITWEB.INI, or use Settings, Connection, in the program: set "server" to the
   address of that machine. The port is 8091 unless the server uses another one.
   SPLITWEB.INI already selects the unencrypted connection (transport=plaintext), the only
   one in this version.
3. Run SPLITWEB.EXE and type an address.

Security
--------
The connection between this program and the server is not encrypted. It has no
confidentiality, authentication or integrity protection. Use it only on a trusted network
that you control and isolate, never across the Internet or another untrusted network, and
never for passwords, credentials or other sensitive browsing.

Licences
--------
Splitweb's own code is under the MIT License (LICENSE.TXT). The program also contains the
Open Watcom C runtime (Sybase Open Watcom Public License 1.0, OWPL.TXT) and the third-party
decoders listed in NOTICE.TXT, which remain under their own licences. Read NOTICE.TXT before
using or passing on this program: it states the terms, the required acknowledgements and
where the Open Watcom runtime source code is available. The same notices are shown by the
program in Help, About.

This software is based in part on the work of the Independent JPEG Group.

Files
-----
SPLITWEB.EXE    the program
SPLITWEB.INI    its configuration
README.TXT      this file
NOTICE.TXT      licences and notices of the third-party components
LICENSE.TXT     the MIT License (Splitweb's own code)
OWPL.TXT        the Sybase Open Watcom Public License 1.0
JPEG-IJG.TXT    libjpeg-turbo's README.ijg (IJG terms), when included
JPEG-LIC.TXT    libjpeg-turbo's LICENSE.md, when included
IJG-9F.TXT      IJG libjpeg 9f's README, in builds with that decoder
BUILD.TXT       build identity: version, source revision, decoder, executable hash
SHA256SUMS.TXT  SHA-256 of every other file
