# Third-party licences

Written by `tools/third_party_licenses.py`; do not edit by hand.

The sources of mxl-test-player are MIT (`LICENSE`). The container image also ships the parts below under their own licences. FFmpeg in Ubuntu is built with **GPL** parts (x264, x265 and others) and has the licence GPL-2.0-or-later. The player in the image is linked with its libraries and with MXL (Apache-2.0, which goes together with version 3 of the GPL, not with version 2). So **the player binary in the image, as a whole, is distributed under the GPL, version 3**. This does not change the licence of the player's own sources. The sources of the Ubuntu packages are at https://launchpad.net/ubuntu.

In the image, `/usr/share/doc/mxl-test-player/` has this file, the licence texts of the parts built into the player (`licenses/`) and the exact package versions of that image (`packages.txt`). The texts of the Ubuntu packages are in `/usr/share/doc/<package>/copyright` and `/usr/share/common-licenses/`.

## Built into the player

| Name | Version | Licence | Source |
| --- | --- | --- | --- |
| MXL | 218ddaa0a08c | Apache-2.0 | https://github.com/dmf-mxl/mxl |
| fmt | 11.1.4 | MIT | https://github.com/fmtlib/fmt |
| spdlog | v1.15.1 | MIT | https://github.com/gabime/spdlog |
| stduuid (with the GSL headers, MIT) | v1.2.3 | MIT | https://github.com/mariusbancila/stduuid |
| picojson | 1.3.0 | BSD-2-Clause | https://github.com/kazuho/picojson |
| stb_image_write | 1.16 | MIT or public domain | https://github.com/nothings/stb |
| vue (web UI) | 3.5.43 | MIT | https://github.com/vuejs/core |
| @vue/runtime-dom (web UI) | 3.5.43 | MIT | https://github.com/vuejs/core |
| @vue/runtime-core (web UI) | 3.5.43 | MIT | https://github.com/vuejs/core |
| @vue/reactivity (web UI) | 3.5.43 | MIT | https://github.com/vuejs/core |
| @vue/shared (web UI) | 3.5.43 | MIT | https://github.com/vuejs/core |
| DejaVu fonts | 2.37 | Bitstream Vera, changes in the public domain | https://dejavu-fonts.github.io/ |
| nlohmann-json | 3.11.3 (Ubuntu 24.04) | MIT | https://github.com/nlohmann/json |

## Ubuntu 24.04 packages in the image

A package lists every licence of its source, also of files that are not in the image. The versions are those of the day this file was written; an image built later can have newer ones.

| Packages | Version | Licences | Source |
| --- | --- | --- | --- |
| libacl1 | 2.3.2-1build1.1 | GPL-2+, LGPL-2+ | https://savannah.nongnu.org/projects/acl/ |
| libasound2-data, libasound2t64 | 1.2.11-1ubuntu0.6 | LPGL-2.1+ | https://www.alsa-project.org/ |
| libaom3 | 3.8.2-2ubuntu0.2 | BSD-2-Clause, BSD-2-clause, BSD-3-clause, Expat, ISC, public-domain-md5 | https://aomedia.googlesource.com/aom/ |
| libapparmor1 | 4.0.1really4.0.1-0ubuntu0.24.04.9 | BSD-3-clause, BSD-3-clause or GPL-2+, GPL-2, GPL-2+, LGPL-2.1+ | https://apparmor.net/ |
| apt, libapt-pkg6.0t64 | 2.8.3 | BSD-3-clause, Expat, GPL-2, GPL-2+ | https://launchpad.net/ubuntu/+source/apt |
| libattr1 | 1:2.5.2-1ubuntu0.1 | GPL-2+, LGPL-2+ | https://savannah.nongnu.org/projects/attr/ |
| libaudit-common, libaudit1 | 1:3.1.2-2.1build1.1 | GPL-2, LGPL-2.1 | https://people.redhat.com/sgrubb/audit/ |
| base-files | 13ubuntu10.5 | GPL | https://launchpad.net/ubuntu/+source/base-files |
| base-passwd | 3.6.3build1 | GPL-2, public-domain | https://launchpad.net/ubuntu/+source/base-passwd |
| bash | 5.2.21-2ubuntu4 | BSD-4-clause-UC, BSD-4-clause-UC and MIT-like, GFDL-NIV-1.3, GPL-2+, GPL-3+, GPL-3+ with Bison exception, Latex2e, MIT-like, permissive | http://tiswww.case.edu/php/chet/bash/bashtop.html |
| libbrotli1 | 1.1.0-2ubuntu0.1 | MIT | https://github.com/google/brotli |
| libbz2-1.0 | 1.0.8-5.1ubuntu0.1 | BSD-variant, GPL-2 | https://sourceware.org/bzip2/ |
| ca-certificates | 20261130ubuntu0.24.04.1 | GPL-2+, MPL-2.0 | https://launchpad.net/ubuntu/+source/ca-certificates |
| libcairo-gobject2, libcairo2 | 1.18.0-3build1 | LGPL-2.1 | https://cairographics.org/ |
| libdebconfclient0 | 0.271ubuntu3 | BSD-2-Clause, BSD-2-clause, GPL-2+ | https://launchpad.net/ubuntu/+source/cdebconf |
| libchromaprint1 | 1.5.1-5 | BSD-3-clause, Expat, LGPL-2.1+ | https://acoustid.org/chromaprint |
| libcjson1 | 1.7.17-1 | Apache-2.0, MIT | https://github.com/DaveGamble/cJSON |
| libcodec2-1.2 | 1.2.0-2build1 | JMVBSD, KISSFFTBSD, LGPL-2.1 | http://rowetel.com/codec2.html |
| coreutils | 9.4-3ubuntu6.3 | BSD-4-clause-UC, FSFULLR, GFDL-NIV-1.3, GPL-3+, GPL-3+ and BSD-4-clause-UC, GPL-3+ and ISC, ISC | http://gnu.org/software/coreutils |
| dash | 0.5.12-6ubuntu5 | BSD-3-Clause, BSD-3-clause, GPL-2+, public-domain | http://gondor.apana.org.au/~herbert/dash/ |
| libdav1d7 | 1.4.1-1build1 | BSD-2-clause, ISC, ISC and BSD-2-clause, public-domain | https://www.videolan.org/projects/dav1d.html |
| libdb5.3t64 | 5.3.28+dfsg2-7 | Artistic or BSD-3-clause, BSD-3-clause, BSD-3-clause-fjord, GPL, GPL or Artistic, GPL-3, MIT-old, Ms-PL, Sleepycat, Sleepycat and BSD-3-clause, TCL-like, X11, zlib | http://www.oracle.com/technetwork/database/database-technologies/berkeleydb/overview/index.html |
| libdbus-1-3 | 1.14.10-4ubuntu4.2 | AFL-2.1, BSD-3-clause, BSD-3-clause and BSD-3-clause-generic, BSD-3-clause-generic, Expat, FSF-unlimited-permission, GPL-2+, GPL-2+ or AFL-2.1, and Expat and Tcl-BSDish, LGPL-2.1+, Tcl-BSDish, autoconf-archive-permissive, g10-permissive | https://dbus.freedesktop.org/ |
| debconf | 1.5.86ubuntu1 | BSD-2-clause | https://launchpad.net/ubuntu/+source/debconf |
| debianutils | 5.17build1 | GPL-2+, SMAIL-GPL, public-domain | https://launchpad.net/ubuntu/+source/debianutils |
| diffutils | 1:3.10-1ubuntu0.1 | FSFAP, FSFULLR, GFDL-NIV-1.3, GPL-2+, GPL-3+, GPL-3+ and FSFULLR, GPL-3+ with autoconf exception, GPL-3+ with texinfo exception, LGPL-2.0+, LGPL-2.1+, LGPL-3.0+, LGPL-3.0+ or GPL-2+, X11, public-domain | https://www.gnu.org/software/diffutils/ |
| dpkg | 1.22.6ubuntu6.6 | GPL-2+, public-domain-s-s-d | https://wiki.debian.org/Teams/Dpkg |
| e2fsprogs, libcom-err2, libext2fs2t64, libss2, logsave | 1.47.0-2.4~exp1ubuntu4.1 | Apache-2, BSD-3-Clause, GPL or MIT-US-export, GPL-2, GPL-2+ with Texinfo exception, ISC, Kazlib, LGPL-2, Latex2e | http://e2fsprogs.sourceforge.net |
| libelf1t64 | 0.190-1.1ubuntu0.2 | BSD-2-clause, GFDL-NIV-1.3, GPL-3+, GPL-3+ with Bison exception, LGPL-2.1+, LGPL-3+ or GPL-2+ | https://sourceware.org/elfutils/ |
| libexpat1 | 2.6.1-2ubuntu0.10 | MIT | https://libexpat.github.io/ |
| ffmpeg, libavcodec60, libavdevice60, libavfilter9, libavformat60, libavutil58, libpostproc57, libswresample4, libswscale7 | 7:6.1.1-3ubuntu5 | BSD-1-clause, BSD-2-clause, BSD-3-clause, BSL, Expat, GPL-2+, GPL-3+, IJG, ISC, LGPL-2+, LGPL-2.1+, LGPL-2.1+ and BSD-2-clause, LGPL-2.1+ and BSD-3-clause, LGPL-2.1+ and BSL, LGPL-2.1+ and Expat, LGPL-2.1+ and Sundry, Sundry, Zlib, man-page, public-domain | https://ffmpeg.org/ |
| libfftw3-double3 | 3.3.10-1ubuntu3 | GPL-2+ | https://fftw.org |
| findutils | 4.9.0-5build1 | BSD-3-clause, BSD-3-clause and/or GPL-3+, FSFAP, FSFULLR, GFDL-NIV-1.3+, GPL with automake exception, GPL-2+, GPL-2+ with Autoconf-data exception, GPL-3+, GPL-3+ with Autoconf-data exception, GPL-3+ with Bison-2.2 exception, ISC, ISC and/or LGPL-2.1+, LGPL-2+, LGPL-2.1+, LGPL-3, LGPL-3+, X11, public-domain | https://savannah.gnu.org/projects/findutils/ |
| libflac12t64 | 1.4.3+ds-2.1ubuntu2 | BSD-3-clause, GFDL-1.1+, GPL-2+, GPL-2+ or LGPL-2.1+, ISC, LGPL-2+, LGPL-2.1+, Public-domain | https://xiph.org/flac/ |
| libflite1 | 2.2-6build3 | see its text | http://cmuflite.org |
| fontconfig, fontconfig-config, libfontconfig1 | 2.15.0-1.1ubuntu2 | see its text | https://www.freedesktop.org/wiki/Software/fontconfig/ |
| fonts-dejavu-core, fonts-dejavu-mono | 2.37-8 | GPL-2+, bitstream-vera | https://dejavu-fonts.github.io/ |
| libfreetype6 | 2.13.2+dfsg-1ubuntu0.2 | BSD-3-Clause, BSL-1.0, Expat, FSFAP, FTL, FTL and Expat, GPL-2+, GPL-3+, MIT-Modern-Variant, MIT-SMC, OpenGroup-MIT, Public-Domain, Zlib | https://freetype.org |
| libfribidi0 | 1.0.13-3build1 | LGPL-2.1+ | http://www.fribidi.org/ |
| libgme0 | 0.6.3-7build1 | LGPL-2.1+, MIT | https://github.com/libgme/game-music-emu |
| gcc-14-base, libgcc-s1, libgfortran5, libgomp1, libstdc++6 | 14.2.0-4ubuntu2~24.04.2 | Artistic, GFDL-1.2, GPL, GPL-3, LGPL | http://gcc.gnu.org/ |
| libgdk-pixbuf-2.0-0, libgdk-pixbuf2.0-common | 2.42.10+dfsg-3ubuntu3.4 | CC0-1.0, GPL-2+, LGPL-2+, LGPL-2+ and LGPL-2.1+ and CC0-1.0, LGPL-2.1+ | https://www.gtk.org/ |
| libglib2.0-0t64 | 2.80.0-6ubuntu3.10 | AFL-2.0, AFL-2.0 or LGPL-2.1+, Apache-2.0 with LLVM exception, CC-BY-SA-3.0, CC0-1.0, CC0-1.0 or Mingw-PD, Expat, FSFULLR, GPL-2+, Iconv-PD, Janik-permissive, Janik-permissive and old-glib-tests, Kuchling-PD, LGPL-2+, LGPL-2.1+, LGPL-2.1+ and Kuchling-PD and Plumb-PD, LGPL-3+, Mingw-PD, Plumb-PD, Unicode-DFS-2016, bzip2-1.0.6, cmph, old-glib-tests | https://wiki.gnome.org/Projects/GLib |
| libc-bin, libc6 | 2.39-0ubuntu8.9 | GFDL-1.3, GPL-2, LGPL-2.1 | https://www.gnu.org/software/libc/libc.html |
| libgmp10 | 2:6.3.0+dfsg-2ubuntu6.1 | GPL-2+, GPL-2+ or LGPL-3+, GPL-3+, GPL-3+ with Bison exception, LGPL-3+ | https://gmplib.org/ |
| gpgv | 2.4.4-2ubuntu17.6 | BSD-3-clause, CC0-1.0, Expat, GPL-2+, GPL-3+, GPL-3+ or BSD-3-clause, LGPL-2.1+, LGPL-3+, LGPL-3+ or GPL-2+, RFC-Reference, TinySCHEME, permissive | https://www.gnupg.org/ |
| libgnutls30t64 | 3.8.3-1.1ubuntu3.6 | , Apache-2.0, BSD-3-Clause, CC0 license, Expat, GPLv3+, LGPLv2.1+, LGPLv3+_or_GPLv2+, The main library is licensed under GNU Lesser | https://www.gnutls.org/ |
| libgraphite2-3 | 1.3.14-2ubuntu0.24.04.1 | Artistic, Artistic or GPL-1+, GPL-1+, GPL-2+, LGPL-2.1+, LGPL-2.1+ or GPL-2+ or MPL-1.1, LGPL-2.1+ or MPL-1.1 or GPL-2+, MPL-1.1, custom-sil-open-font-license, public-domain | https://graphite.sil.org/ |
| grep | 3.11-4build1 | GPL-3+ | https://www.gnu.org/software/grep/ |
| gzip | 1.12-1ubuntu3.2 | FSF-manpages, GFDL-1.3+-no-invariant, GPL-3+ | https://www.gnu.org/software/gzip/ |
| libharfbuzz0b | 8.3.0-2ubuntu0.1 | Apache-2.0, CC0-1.0, Expat, FSFAP, FSFUL, FSFULLR, GPL-2+ with AutoConf exception, GPL-2+ with Font exception, GPL-2+ with LibTool exception, GPL-3+, GPL-3+ with AutoConf exception, ISC, LGPL-2.1+, MIT, Monotype, OFL-1.1, UFL-1.0, Unicode | https://www.freedesktop.org/wiki/Software/HarfBuzz |
| libhwy1t64 | 1.0.7-8.1build1 | Apache-2.0 | https://github.com/google/highway |
| hostname | 3.23+nmu2ubuntu2 | GPL-2 | https://launchpad.net/ubuntu/+source/hostname |
| libicu74 | 74.2-1ubuntu3.3 | GPL-3, MIT | https://icu.unicode.org/ |
| init-system-helpers | 1.66ubuntu1 | BSD-3-clause, GPL-2+ | https://launchpad.net/ubuntu/+source/init-system-helpers |
| libjack-jackd2-0 | 1.9.21~dfsg-3ubuntu3 | BSD-2-clause, BSD-3-clause, Expat, GPL-2, GPL-2+, GPL-2~either, GPL-2~or, GPL-3+, LGPL-2+, LGPL-2.1+, public-domain~Kroon | https://jackaudio.org/ |
| libjbig0 | 2.1-6.1ubuntu2 | GPL-2+ | http://www.cl.cam.ac.uk/~mgk25/jbigkit/ |
| libjxl0.7 | 0.7.0-10.2ubuntu6.1 | BSD-3-clause-Google, ISC-License | https://github.com/libjxl/libjxl |
| libkeyutils1 | 1.6.3-3build1 | GPL-2+, LGPL-2+ | https://git.kernel.org/pub/scm/linux/kernel/git/dhowells/keyutils.git |
| libgssapi-krb5-2, libk5crypto3, libkrb5-3, libkrb5support0 | 1.20.1-6ubuntu2.13 | GPL-2 | https://web.mit.edu/kerberos/ |
| libmp3lame0 | 3.100-6build1 | BSD-3-clause, GPL-1+, LGPL-2+, LGPL-2.1+, zlib/libpng | https://lame.sourceforge.io/ |
| libblas3, liblapack3 | 3.12.0-3build1.1 | BSD-3-clause, BSD-3-clause-intel | https://www.netlib.org/lapack/ |
| liblcms2-2 | 2.14-2ubuntu0.1 | GPL-2+, GPL-3, IJG, MIT | http://www.littlecms.com/ |
| liblerc4 | 4.0.0+ds-4ubuntu2 | Apache-2.0 | https://github.com/Esri/lerc |
| libass9 | 1:0.17.1-2build1 | GPL-2+, ISC, NTP, Unlicense | https://github.com/libass/libass |
| libassuan0 | 2.5.6-1build1 | GAP, GAP~FSF, GPL-2+, GPL-2+ with libtool exception, GPL-3+, LGPL-2.1+, LGPL-3+ | https://www.gnupg.org/related_software/libassuan/index.html |
| libasyncns0 | 0.8-6build4 | LGPL-2.1+ | http://0pointer.de/lennart/projects/libasyncns/ |
| libavc1394-0 | 0.5.4-5build3 | GPL-2+, LGPL-2.1+ | http://sourceforge.net/projects/libavc1394/ |
| libbluray2 | 1:1.3.4-1build1 | BSD-3-clause, GPL-2+, LGPL-2.1+, MPL-1.0, MPL-1.0 or GPL-2+ or LGPL-2.1+, custom | https://www.videolan.org/developers/libbluray.html |
| libbs2b0 | 3.1.0+dfsg-7build1 | Expat, FSF-unlimited, GPL-2+, GPL-3+, MIT+FSF-public | https://bs2b.sourceforge.net/ |
| libbsd0 | 0.12.1-1build1.1 | BSD-2-clause, BSD-2-clause-NetBSD, BSD-2-clause-author, BSD-2-clause-verbatim, BSD-3-clause, BSD-3-clause-John-Birrell, BSD-3-clause-Regents, BSD-3-clause-Regents and BSD-2-clause-NetBSD, BSD-3-clause-author, BSD-5-clause-Peter-Wemm, Beerware, Expat, ISC, ISC-Original, public-domain | https://libbsd.freedesktop.org/ |
| libcaca0 | 0.99.beta20-4ubuntu0.3 | GPL, GPL-2+, ISC, LGPL-2+, WTFPL-2 | http://caca.zoy.org/wiki/libcaca |
| libcap-ng0 | 0.8.4-2build2 | GPL-2+, GPL-3, LGPL-2.1+ | https://people.redhat.com/sgrubb/libcap-ng |
| libcap2 | 1:2.66-5ubuntu2.4 | BSD-3-clause, BSD-3-clause or GPL-2, BSD-3-clause or GPL-2+, GPL-2, GPL-2+ | https://sites.google.com/site/fullycapable/ |
| libcdio19t64 | 2.1.0-4.1ubuntu1.2 | GFDL-1.2, GPL-2+ with autoconf-macro exception, GPL-3, GPL-3 and GFDL-1.2 | https://www.gnu.org/software/libcdio/ |
| libcdio-cdda2t64, libcdio-paranoia2t64 | 10.2+2.0.1-1.1build2 | GFDL-1.2, GPL-3 | https://www.gnu.org/software/libcdio/ |
| libdatrie1 | 0.2.13-3build1 | GPL-2+, LGPL-2.1+ | https://linux.thai.net/projects/libthai |
| libdc1394-25 | 2.2.6-4build1 | GPL-2, LGPL-2.1 | https://sourceforge.net/projects/libdc1394/ |
| libdecor-0-0 | 0.2.2-1build2 | Expat, GPL-3.0+ | https://gitlab.freedesktop.org/libdecor/libdecor |
| libdeflate0 | 1.19-1build1.1 | Expat | https://github.com/ebiggers/libdeflate |
| libdrm-amdgpu1, libdrm-common, libdrm-intel1, libdrm2 | 2.4.125-1ubuntu0.1~24.04.2 | see its text | https://gitlab.freedesktop.org/mesa/drm/ |
| libedit2 | 3.1-20230828-1build1 | BSD-3-clause | https://www.thrysoee.dk/editline/ |
| libffi8 | 3.4.6-1build1 | Expat, GPL, GPL-2+, GPL-3+, MPL-1.1 or GPL-2+ or LGPL-2.1+, X11, public-domain | https://sourceware.org/libffi/ |
| libgcrypt20 | 1.10.3-2ubuntu0.2 | see its text | https://gnupg.org/software/libgcrypt/ |
| libgl1, libglvnd0, libglx0 | 1.7.0-1build1 | 	Apache-2.0, 	BSD-1-clause, 	GPL, 	GPL-3+, 	MIT, 	public-domain, Apache-2.0, BSD-1-clause, GPL, GPL-3+, MIT | https://gitlab.freedesktop.org/glvnd/libglvnd |
| libgpg-error0 | 1.47-3build2.1 | BSD-3-clause, GPL-3+, LGPL-2.1+, LGPL-2.1+ or BSD-3-clause, g10-permissive | https://www.gnupg.org/related_software/libgpg-error/ |
| libgsm1 | 1.0.22-1build1 | TU-Berlin-2.0 | http://www.quut.com/gsm/ |
| libidn2-0 | 2.3.7-2build1.1 | GPL-2+, GPL-3+, LGPL-3+, LGPL-3+ or GPL-2+, Unicode | https://www.gnu.org/software/libidn/#libidn2 |
| libiec61883-0 | 1.2.0-6build1 | see its text | https://ieee1394.wiki.kernel.org/index.php/Main_Page |
| libjpeg-turbo8 | 2.1.5-2ubuntu2 | BSD-3-clause, BSD-BY-LC-NE, Expat, NTP, Zlib, zlib | https://www.libjpeg-turbo.org/ |
| libjpeg8 | 8c-2ubuntu11 | LGPL-2.1 | https://launchpad.net/ubuntu/+source/libjpeg8-empty |
| libmd0 | 1.1.0-2build1.1 | BSD-2-clause, BSD-2-clause-NetBSD, BSD-3-clause, BSD-3-clause-Aaron-D-Gifford, Beerware, ISC, public-domain-md4, public-domain-md5, public-domain-sha1 | https://www.hadrons.org/software/libmd/ |
| libmysofa1 | 1.3.2+dfsg-2ubuntu2 | BSD-3-clause, CC-BY-4.0, CC-BY-SA-3.0, cipic, listen-ircam, mit-kemar, public-domain | https://github.com/hoene/libmysofa |
| libogg0 | 1.3.5-3build1 | BSD-3-clause, rfc3533-license, rfc5334-license | https://xiph.org/ogg/ |
| libopenmpt0t64 | 0.7.3-1.1build3 | BSD-3-clause, BSD-3-clause or BSL-1.0, BSL-1.0, GNU-All-Permissive-License, GNU-All-Permissive-License-FSF, GPL-2+ with Autoconf exception, GPL-2+ with LibTool exception, GPL-3+ with AutoConf exception, GPL-3+ with Autoconf Macros exception, X11 | https://lib.openmpt.org/libopenmpt/ |
| libpciaccess0 | 0.17-3ubuntu0.24.04.3 | GPL | https://launchpad.net/ubuntu/+source/libpciaccess |
| libpgm-5.3-0t64 | 5.3.128~dfsg-2.1build1 | BSD-3-clause, BSD-3-clause and ISC, ISC, LGPL-2+, LGPL-2.1 | https://github.com/steve-o/openpgm |
| libplacebo338 | 6.338.2-2build1 | CC0, Expat, LGPL-2.1+, LGPL-2.1+ and CC0, LGPL-2.1+ and Zlib, LGPL-2.1+ or Expat, Zlib | https://code.videolan.org/videolan/libplacebo |
| libpng16-16t64 | 1.6.43-5ubuntu0.7 | Apache-2.0, BSD-3-clause, BSD-like-with-advertising-clause, GPL-2+, GPL-2+ or BSD-like-with-advertising-clause, expat, libpng, libpng OR Apache-2.0 OR BSD-3-clause | http://libpng.org/pub/png/libpng.html |
| librabbitmq4 | 0.11.0-1ubuntu0.2 | BSD-Author, Expat | https://github.com/alanxz/rabbitmq-c |
| libraw1394-11 | 2.1.2-2build3 | see its text | https://ieee1394.wiki.kernel.org/ |
| librist4 | 0.2.10+dfsg-2 | BSD-1-clause, BSD-2-clause, ISC, public-domain | https://code.videolan.org/rist/librist |
| librsvg2-2 | 2.58.0+dfsg-1ubuntu0.1 | 0BSD, Apache-2.0, Apache-2.0, and BSD-2-clause, and BSD-3-clause, and Expat, and Apache-2.0 or Expat or 0BSD, and Apache-2.0 or Boost-1.0, and Apache-2.0 or Expat, and Expat or Unlicense, and MPL-2.0, and Sun-permissive, and zlib, BSD-2-clause, BSD-3-clause, Boost-1.0, CC-zero-waive-1.0-us, Expat, FSFAP, LGPL-2+, MPL-2.0, OFL-1.1, Sun-permissive, Unlicense, zlib | https://wiki.gnome.org/Projects/LibRsvg |
| libsamplerate0 | 0.2.2-4build1 | BSD-2-clause, FSFAP, GPL-2+, GPL-3+ | https://libsndfile.github.io/libsamplerate/ |
| libsdl2-2.0-0 | 2.30.0+dfsg-1ubuntu3.1 | Apache-2.0, BSD-3-clause, BSD-3-clause or GPL-3 or hidapi-orig, and zlib/libpng, BSD-3-clause-chromium, BSD-3-clause-kitware, BrownUn_UnCalifornia_ErikCorry, Expat, Expat and MIT-open-group, Expat-like, GPL-3, Gareth_McCaughan, LGPL-2.1+, MIT-open-group, Mozilla-permissive, Mozilla-permissive and Expat and zlib/libpng, PublicDomain_David_Ludwig, PublicDomain_Edgar_Simo, PublicDomain_Sam_Lantinga, RSA_Data_Security, SGI-Free-Software-License-B, SunPro, hidapi-orig, zlib-libpng-like-permissive, zlib/libpng, zlib/libpng and Expat-like and Apache-2.0, zlib/libpng and RSA_Data_Security, zlib/libpng and zlib-libpng-like-permissive | https://www.libsdl.org/ |
| libseccomp2 | 2.5.5-1ubuntu3.1 | LGPL-2.1 | https://github.com/seccomp/libseccomp |
| libselinux1 | 3.5-2ubuntu2.1 | GPL-2, public-domain | https://selinuxproject.org |
| libsemanage-common, libsemanage2 | 3.5-1build5 | GPL-2, LGPL-2.1+ | https://selinuxproject.org |
| libsepol2 | 3.5-2build1 | GPL-2, GPL-2+, LGPL-2.1+, Zlib | https://selinuxproject.org |
| libsndfile1 | 1.2.2-1ubuntu5.24.04.3 | Apache-2.0, BSD-2-clause, BSD-3-clause, BSD-3-clause and LGPL-2.1+, FSFAP, GPL-2+, GPL-3+, LGPL-2+, LGPL-2.1+, NTP, gsm, sun | http://www.mega-nerd.com/libsndfile/ |
| libsodium23 | 1.0.18-1ubuntu0.24.04.1 | BSD-2-clause, CC0, GPL-2+, ISC, MIT, public-domain | https://www.libsodium.org/ |
| libsoxr0 | 0.1.3-4build3 | LGPL-2.1+, Spherepack, permissive1, permissive2 | http://sourceforge.net/projects/soxr/ |
| libssh-gcrypt-4 | 0.10.6-2ubuntu0.6 | BSD-2-clause, BSD-3-clause, LGPL-2.1, LGPL-2.1+~OpenSSL, LGPL-2.1+~OpenSSL or BSD-2-clause or BSD-3-clause, public-domain | https://www.libssh.org/ |
| libtasn1-6 | 4.19.0-3ubuntu0.24.04.2 | GFDL-1.3, GPL-3, LGPL, LGPL-2.1 | https://www.gnu.org/software/libtasn1/ |
| libthai-data, libthai0 | 0.1.29-2build1 | GPL-2+, LGPL-2.1+ | https://linux.thai.net/projects/libthai |
| libtheora0 | 1.1.1+dfsg.1-16.1build3 | BSD-3-Clause | https://www.theora.org/ |
| libudfread0 | 1.1.2-1build1 | GPL-2+ with autoconf-macro exception, LGPL-2.1+ | https://www.videolan.org/developers/libudfread.html |
| libunibreak5 | 5.1-2build1 | Zlib, unicode-data | https://github.com/adah1972/libunibreak |
| libunistring5 | 1.1-2build1.1 | FreeSoftware, GFDL-NIV-1.2+, GPL-2+, GPL-2+ with distribution exception, GPL-2+ with distribution exception, Expat and GPL-2+, GPL-3+, GPL-3+ or GFDL-NIV-1.2+, LGPL-3+, LGPL-3+ or GPL-2+, X11 | https://www.gnu.org/software/libunistring/ |
| libusb-1.0-0 | 2:1.0.27-1 | GPL-2, LGPL-2.1 | http://www.libusb.info |
| libva-drm2, libva-x11-2, libva2 | 2.20.0-2ubuntu0.2 | Expat, Expat-advertising, GPL-2+, other | https://github.com/intel/libva |
| libvdpau1 | 1.5-2build1 | Expat, other | https://www.freedesktop.org/wiki/Software/VDPAU/ |
| libvidstab1.1 | 1.1.0-2build1 | GPL-2.0+ | http://public.hronopik.de/vid.stab/ |
| libvorbis0a, libvorbisenc2, libvorbisfile3 | 1.3.7-1build3 | BSD-3-Clause, RFC-special | https://www.xiph.org/vorbis/ |
| libvpx9 | 1.14.0-1ubuntu2.3 | BSD-3-Clause, ISC, public-domain | https://www.webmproject.org |
| libsharpyuv0, libwebp7, libwebpmux3 | 1.3.2-0.4build3 | Apache-2.0, BSD-3-Clause | https://developers.google.com/speed/webp/ |
| libx11-6, libx11-data, libx11-xcb1 | 2:1.8.7-1ubuntu0.1 | see its text | https://launchpad.net/ubuntu/+source/libx11 |
| libxau6 | 1:1.0.9-1build6 | see its text | https://launchpad.net/ubuntu/+source/libxau |
| libxcb-dri3-0, libxcb-glx0, libxcb-present0, libxcb-randr0, libxcb-render0, libxcb-shape0, libxcb-shm0, libxcb-sync1, libxcb-xfixes0, libxcb1 | 1.15-1ubuntu2 | see its text | https://xcb.freedesktop.org |
| libcrypt1 | 1:4.4.36-4build1 | see its text | https://launchpad.net/ubuntu/+source/libxcrypt |
| libxcursor1 | 1:1.2.1-1build1 | see its text | https://www.x.org |
| libxdmcp6 | 1:1.1.3-0ubuntu6 | see its text | https://launchpad.net/ubuntu/+source/libxdmcp |
| libxext6 | 2:1.3.4-1build2 | see its text | https://launchpad.net/ubuntu/+source/libxext |
| libxfixes3 | 1:6.0.0-2build1 | see its text | https://launchpad.net/ubuntu/+source/libxfixes |
| libxi6 | 2:1.8.1-1ubuntu0.2 | see its text | https://www.x.org/ |
| libxkbcommon0 | 1.6.0-1build1 | see its text | https://www.xkbcommon.org/ |
| libxml2 | 2.9.14+dfsg-1.3ubuntu3.10 | ISC, MIT-1 | http://xmlsoft.org |
| libxrandr2 | 2:1.5.2-2build1 | see its text | https://launchpad.net/ubuntu/+source/libxrandr |
| libxrender1 | 1:0.9.10-1.1ubuntu0.1 | see its text | https://launchpad.net/ubuntu/+source/libxrender |
| libxshmfence1 | 1.3-1build5 | see its text | https://launchpad.net/ubuntu/+source/libxshmfence |
| libxss1 | 1:1.2.3-1build3 | see its text | https://launchpad.net/ubuntu/+source/libxss |
| libxv1 | 2:1.0.11-1.1build1 | see its text | https://launchpad.net/ubuntu/+source/libxv |
| libxxf86vm1 | 1:1.1.4-1build4 | see its text | https://launchpad.net/ubuntu/+source/libxxf86vm |
| libzstd1 | 1.5.5+dfsg2-2build1.1 | BSD-3-clause, BSD-3-clause or GPL-2, Expat, GPL-2, zlib | https://github.com/facebook/zstd |
| liblilv-0-0 | 0.24.22-1build1 | 0BSD, 0BSD or ISC, ISC | https://drobilla.net/software/lilv.html |
| libllvm20 | 1:20.1.2-0ubuntu1~24.04.3 | APACHE-2-LLVM-EXCEPTIONS, BSD-3-Clause, BSD-3-clause, MIT, Python, solar-public-domain | https://www.llvm.org/ |
| libsensors-config, libsensors5 | 1:3.6.0-9build1 | GPL-2, LGPL-2.1 | https://hwmon.wiki.kernel.org/lm_sensors |
| liblz4-1 | 1.9.4-1build1.1 | BSD-2-clause, GPL-2+, GPL-2+ or BSD-2-clause | https://github.com/lz4/lz4 |
| mawk | 1.3.4.20240123-1build1 | CC-BY-3.0, GPL-2.0-only, X11 | https://invisible-island.net/mawk/ |
| libmbedcrypto7t64 | 2.28.8-1 | Apache-2.0, Apache-2.0 or GPL-2+, GPL-2+ | https://www.trustedfirmware.org/projects/mbed-tls/ |
| libgbm1, libgl1-mesa-dri, libglx-mesa0, mesa-libgallium | 25.2.8-0ubuntu0.24.04.5 | (MIT OR Apache-2.0) AND Unicode-DFS-2016, Apache-2.0, Apache-2.0 OR MIT, BSD-2-clause, BSD-3-google, BSL, GPL, GPL-1+, GPL-2, GPL-2 or MIT, Khronos, MIT, MIT OR Apache-2.0, MLAA, SGI, Unicode-DFS-2016 | https://mesa3d.org/ |
| libmpg123-0t64 | 1.32.5-1ubuntu1.1 | LGPL-2.1 | http://mpg123.org/ |
| libncursesw6, libtinfo6, ncurses-base, ncurses-bin | 6.4+20240113-1ubuntu2.2 | BSD-3-clause, MIT/X11, X11 | https://invisible-island.net/ncurses/ |
| libhogweed6t64, libnettle8t64 | 3.9.1-2.2build1.1 | Expat, GAP, GPL-2, GPL-2+, GPL-3+ with Autoconf exception, LGPL-2+, LGPL-3+, LGPL-3+ or GPL-2+, public-domain | http://www.lysator.liu.se/~nisse/nettle/ |
| libnorm1t64 | 1.5.9+dfsg-3.1build1 | BSD-2-clause, BSD-3-clause, BSD-4-clause-UC, NRL-2-clause, NRL-3-clause | https://www.nrl.navy.mil/itd/ncs/products/norm |
| libnpth0t64 | 1.6-3.1build1 | LGPL-2.1+ | https://www.gnupg.org/ |
| libnuma1 | 2.0.18-1ubuntu0.24.04.1 | GPL, LGPL | https://github.com/numactl/numactl |
| ocl-icd-libopencl1 | 2.3.2-1build1 | BSD-2-Clause | https://github.com/OCL-dev/ocl-icd |
| libvpl2 | 2023.3.0-1build1 | Apache-2.0, BSD-3-clause, MIT | https://github.com/oneapi-src/oneVPL |
| libopenal-data, libopenal1 | 1:1.23.1-4build1 | Apache-2.0, BSD-3-clause, Expat, GPL-2+, GPL-3+, LGPL-2+ | https://github.com/kcat/openal-soft |
| libopenjp2-7 | 2.5.0-2ubuntu0.6 | BSD-2, BSD-3, LIBPNG, LIBTIFF, LIBTIFF-GLARSON, LIBTIFF-PIXAR, MIT, ZLIB, public-domain | https://www.openjpeg.org |
| libssl3t64, openssl | 3.0.13-0ubuntu3.18 | Apache-2.0, Artistic, Artistic or GPL-1+, GPL-1+ | https://www.openssl.org/ |
| libopus0 | 1.4-1build1 | BSD-2-clause, BSD-3-clause | http://www.opus-codec.org |
| libp11-kit0 | 0.25.3-4ubuntu2.2 | Apache-2.0, BSD-3-clause, FSFAP, FSFULLR, GPL-2+ with Autoconf-data exception, GPL-3+ with Autoconf-data exception, ISC, LGPL-2.1+, X11, customFSFUL, customFSFULLRWD | https://p11-glue.github.io/p11-glue/p11-kit.html |
| libpam-modules, libpam-modules-bin, libpam-runtime, libpam0g | 1.5.3-5ubuntu5.7 | BSD-3-clause or GPL, BSD-tcp_wrappers, Beerware, GPL-2, GPL-2+, GPL-3, GPL-3+ with Bison exception, LGPL-2+, public-domain | http://www.linux-pam.org/ |
| libpango-1.0-0, libpangocairo-1.0-0, libpangoft2-1.0-0 | 1.52.1+ds-1ubuntu0.24.04.1 | Apache-2, Apache-2 and Bitstream-Vera and OFL-1.1, Bitstream-Vera, Chromium-BSD-style, Example, ICU, LGPL-2+, LGPL-2+ and ICU, LGPL-2+ and LGPL-2.1+, LGPL-2+ and TCL, LGPL-2.1+, OFL-1.1, TCL, Unicode | https://www.pango.org/ |
| libpcre2-8-0 | 10.42-4ubuntu2.1 | BSD-2-clause, BSD-3-clause, BSD-3-clause-Cambridge with BINARY LIBRARY-LIKE PACKAGES exception, X11, public-domain | https://pcre.org/ |
| perl-base | 5.38.2-3.2ubuntu0.6 | Artistic, Artistic or GPL-1+ or Artistic-dist, Artistic-2, Artistic-dist, BSD-3-clause, BSD-3-clause-GENERIC, BSD-3-clause-with-weird-numbering, BSD-4-clause-POWERDOG, BZIP, CC0-1.0, DONT-CHANGE-THE-GPL, Expat, Expat or GPL-1+ or Artistic, FSFAP, GPL-1+, GPL-1+ or Artistic, GPL-1+ or Artistic or Artistic-dist, GPL-1+ or Artistic, and BSD-3-clause-GENERIC, GPL-1+ or Artistic, and BSD-4-clause-POWERDOG, GPL-1+ or Artistic, and Expat, GPL-1+ or Artistic, and Unicode, GPL-2+, GPL-2+ or Artistic, GPL-3+-WITH-BISON-EXCEPTION, LGPL-2.1, REGCOMP, REGCOMP, and GPL-1+ or Artistic, SDBM-PUBLIC-DOMAIN, TEXT-TABS, Unicode, ZLIB | http://dev.perl.org/perl5/ |
| libpixman-1-0 | 0.42.2-1build1 | see its text | http://pixman.org/ |
| libpocketsphinx3 | 0.8.0+real5prealpha+1-15ubuntu5 | BSD-2, BSD-3-clause, GPL-2+ | http://cmusphinx.sourceforge.net/ |
| libproc2-0, procps | 2:4.0.4-4ubuntu3.3 | GPL-2.0+, LGPL-2.0+, LGPL-2.1+ | https://gitlab.com/procps-ng/procps |
| libpulse0 | 1:16.1+dfsg1-2ubuntu10.1 | GPL-2+, LGPL-2+, LGPL-2.1+, other | https://www.pulseaudio.org |
| librubberband2 | 3.3.0+dfsg-2build1 | BSD-3-clause, Expat, GPL-2+, Zlib, other-1 | https://www.breakfastquay.com/rubberband/ |
| librav1e0 | 0.7.1-2 | BSD-2-Clause, BSD-2-clause, ISC | https://github.com/xiph/rav1e |
| sed | 4.9-2ubuntu0.24.04.1 | BSD-4-clause-UC, BSL-1, GFDL-NIV-1.3+, GPL-3+, GPL-3+ and ISC, ISC, X11, pcre | https://www.gnu.org/software/sed/ |
| sensible-utils | 0.0.22 | All-permissive, BSD-2-clause, GPL-2+, configure, installsh | https://launchpad.net/ubuntu/+source/sensible-utils |
| libserd-0-0 | 0.32.2-1 | 0BSD, BSD-3-clause, ISC | https://drobilla.net/software/serd.html |
| login, passwd | 1:4.13+dfsg1-4ubuntu3.2 | BSD-3-clause, GPL-1, GPL-2+, public-domain | https://github.com/shadow-maint/shadow |
| shared-mime-info | 2.4-4 | see its text | https://freedesktop.org/wiki/Software/shared-mime-info |
| libshine3 | 3.1.1-2build1 | GPL-2+, LGPL-2 | https://github.com/savonet/shine |
| libslang2 | 2.3.3-3ubuntu0.1 | GPL-2+ | http://www.jedsoft.org/slang/ |
| libsnappy1v5 | 1.1.10-1build1 | BSD-3-Clause, CC-BY-3.0, CC-BY-4.0, MIT, public-domain | https://google.github.io/snappy/ |
| libsndio7.0 | 1.9.0-0.3build3 | ISC, ISC-packaging | https://www.sndio.org/ |
| libsord-0-0 | 0.16.16-2build1 | ISC | https://drobilla.net/software/sord.html |
| libspeex1 | 1.2.1-2ubuntu2.24.04.2 | BSD-3-Clause, BSD-3-Clause and custom-1, GFDL-1.1-or-later, LGPL-2.0-or-later, custom-1 | https://www.speex.org/ |
| libsphinxbase3t64 | 0.8+5prealpha+1-17build2 | BSD-2-clause, BSD-2-clause-beyond, BSD-3-clause, BSD-3-clause-carnegie, GPL-2+, lucent, u-o-tennesee | https://cmusphinx.sourceforge.net/ |
| libsratom-0-0 | 0.6.16-1build1 | ISC | https://drobilla.net/software/sratom/ |
| libsrt1.5-gnutls | 1.5.3-1build2 | BSD-3-clause, LGPL-2.1+, MPL-2.0, Zlib, unlicense | https://github.com/Haivision/srt |
| libsvtav1enc1d1 | 1.7.0+dfsg-2build1 | BSD-2-clause, BSD-3-Clause-Clear, BSD-3-clause, Expat, ISC, LGPL-2.1+ | https://gitlab.com/AOMediaCodec/SVT-AV1 |
| libsystemd0, libudev1 | 255.4-1ubuntu8.17 | CC0-1.0, Expat, GPL-2 with Linux-syscall-note exception, GPL-2+, LGPL-2.1+, public-domain | https://www.freedesktop.org/wiki/Software/systemd |
| sysvinit-utils | 3.08-6ubuntu3 | GPL-2.0, GPL-2.0+, GPL-3.0, LGPL-2.1+ | https://github.com/slicer69/sysvinit |
| tar | 1.35+dfsg-3ubuntu0.4 | GPL-2+, GPL-3+, GPL-3+ with Bison exception, LGPL-2.1+, LGPL-3+ | https://www.gnu.org/software/tar/ |
| libtiff6 | 4.5.1+git230720-4ubuntu2.7 | Hylafax | https://libtiff.gitlab.io/libtiff/ |
| libtwolame0 | 0.4.0-2build3 | LGPL-2+ | http://www.twolame.org |
| ubuntu-keyring | 2023.11.28.1 | GPL | https://launchpad.net/ubuntu/+source/ubuntu-keyring |
| unminimize | 0.2.1 | GPL-2.0+ | https://launchpad.net/ubuntu/+source/unminimize |
| bsdutils, libblkid1, libmount1, libsmartcols1, libuuid1, mount, util-linux | 1:2.39.3-9ubuntu6.6 | BSD-3-clause, BSD-4-clause, BSLA, GPL-2, GPL-2+, GPL-3+, LGPL, LGPL-2+, LGPL-2.1+, LGPL-3+, MIT, public-domain | https://www.kernel.org/pub/linux/utils/util-linux/ |
| libvulkan1 | 1.3.275.0-1build1 | Apache-2.0, MIT, MIT or Apache-2.0 | https://github.com/KhronosGroup/Vulkan-Loader |
| libwayland-client0, libwayland-cursor0, libwayland-egl1 | 1.22.0-2.1build1 | X11 | https://wayland.freedesktop.org/ |
| libx264-164 | 2:0.164.3108+git31e19f9-1 | BSD-3-clause, Expat, GPL-2+, GPL-2+ with other exception, ISC, LGPL-2.1+, public-domain | https://www.videolan.org/developers/x264.html |
| libx265-199 | 3.5-2build1 | Expat, GPL-2+, ISC, LGPL-2.1+ | http://x265.org |
| xkb-data | 2.41-2ubuntu1.1 | see its text | https://www.freedesktop.org/Software/XKeyboardConfig |
| x11-common | 1:7.7+23ubuntu3 | GPL | https://www.x.org/ |
| libxvidcore4 | 2:1.3.7-1build1 | GPL-2+, LGPL-2+ | https://labs.xvid.com/source/ |
| libxxhash0 | 0.8.2-2build1 | BSD-2-clause, BSD-2-clause or GPL-2+, GPL-2+ | https://cyan4973.github.io/xxHash |
| liblzma5 | 5.6.1+really5.4.5-1ubuntu0.3 | , Autoconf, GPL-2, GPL-2+, LGPL-2.1+, PD, PD-debian, config-h, noderivs, none, permissive-fsf, permissive-nowarranty, probably-PD | https://tukaani.org/xz/ |
| libzmq5 | 4.3.5-1build2 | LGPL-2.0+, MIT, MPL-2.0 | https://www.zeromq.org/ |
| libzimg2 | 3.0.5+ds1-1build1 | GPL-3+ with AutoConf exception, WTFPL-2 | https://github.com/sekrit-twc/zimg |
| libzix-0-0 | 0.4.2-2build1 | 0BSD, 0BSD or ISC, ISC | https://gitlab.com/drobilla/zix |
| zlib1g | 1:1.3.dfsg-3.1ubuntu2.2 | Zlib | http://zlib.net/ |
| libzvbi-common, libzvbi0t64 | 0.2.42-2 | BSD-2-Clause, BSD-3-Clause, GPL-2, GPL-2+, GPL-2+ or BSD-3-Clause, LGPL-2+, LGPL-2.1+, MIT | https://github.com/zapping-vbi/zvbi |
