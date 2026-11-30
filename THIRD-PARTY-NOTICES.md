# Third-party notices

NetShares itself is under the MIT license (see [LICENSE](LICENSE)). It uses the following third-party
software. This file is also installed with the package, as
`/usr/share/doc/netshares/third-party-notices.md`.

## Libraries used from Debian's packages

These are not part of the NetShares package. They are separate Debian packages that the package depends
on, installed by apt, and NetShares links to them dynamically at run time. Each package carries its
own copyright and license file in `/usr/share/doc/<package>/copyright`, and its source code is
available from Debian (`apt source <package>`) and from the project's own site.

| Library | Used for | License | Debian package | Source |
| --- | --- | --- | --- | --- |
| libsmb2 | SMB 2/3 client | LGPL-2.1 | `libsmb2-6` | https://github.com/sahlberg/libsmb2 |
| libssh | SFTP client | LGPL-2.1 | `libssh-4` | https://www.libssh.org/ |
| libcurl | WebDAV (HTTP and HTTPS) client | curl license (MIT-style) | `libcurl4t64` | https://curl.se/ |
| expat | Reading WebDAV's XML answers | MIT | `libexpat1` | https://libexpat.github.io/ |
| OpenSSL (libcrypto) | Certificate fingerprints | Apache-2.0 | `libssl3t64` | https://www.openssl.org/ |
| FreeType, libpng, libjpeg-turbo, zlib | Fonts and images | FreeType / BSD-style / zlib | `libfreetype6`, `libpng16-16`, `libjpeg62-turbo`, `zlib1g` | Debian |

libsmb2 and libssh are licensed under the GNU Lesser General Public License, version 2.1
(https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html). NetShares uses them as shared libraries,
unmodified, so you can replace them with any compatible version (for example a newer Debian package)
without changing NetShares.

## Fonts and icons

- **DejaVu fonts** (Bitstream Vera license and public domain): not bundled; loaded from Debian's
  `fonts-dejavu-core` package.
- **Phosphor Icons** (MIT): bundled in `assets/fonts/`. The license is in
  [assets/fonts/LICENSE.txt](assets/fonts/LICENSE.txt), installed as
  `/usr/share/doc/netshares/third-party-assets-license.txt`.

## Compiled into NetShares

### LVGL

The graphics library, https://lvgl.io/, version 9.5.

```text
MIT licence
Copyright (c) 2025 LVGL Kft

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
associated documentation files (the "Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the
following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial
portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT
LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN
NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

### QR Code generator library

Part of LVGL (`src/libs/qrcode`), used for the About screen's QR code.
https://www.nayuki.io/page/qr-code-generator-library

```text
Copyright © 2025 Project Nayuki. (MIT License)
https://www.nayuki.io/page/qr-code-generator-library

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
associated documentation files (the "Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the
following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial
portions of the Software.

The Software is provided "as is", without warranty of any kind, express or implied, including but not
limited to the warranties of merchantability, fitness for a particular purpose and noninfringement. In
no event shall the authors or copyright holders be liable for any claim, damages or other liability,
whether in an action of contract, tort or otherwise, arising from, out of or in connection with the
Software or the use or other dealings in the Software.
```

### {fmt}

The formatting library used for log messages, https://fmt.dev/ (MIT). Device builds compile it in when
the build system has no {fmt} package; otherwise it comes from Debian's `libfmt10`. Its license allows
compiled-in copies without this notice; it's listed here for completeness.

### CardputerZero Template

NetShares is derived from the CardputerZero Template (MIT), https://github.com/CardputerZero/Template.
Its copyright notice is part of NetShares' own [LICENSE](LICENSE).
