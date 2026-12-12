Splitweb @VERSION@ for Windows 95 and later
===========================================

Splitweb shows web pages on old computers. A Splitweb server on a modern machine runs the
browser and sends each page as a display description; this program (SPLITWEB.EXE) draws it,
scrolls it and follows links locally.

Starting
--------
1. Start a Splitweb server of the same protocol version on another machine of your
   isolated network.
2. Edit SPLITWEB.INI, or use Settings, Connection, in the program: set "server" to the
   address of that machine. The port is 8091 unless the server uses another one.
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
