# Security

[← Manual](README.md)

- [Summary](#summary)
- [What a file can and cannot do](#what-a-file-can-and-cannot-do)
- [Protection against specific attacks](#protection-against-specific-attacks)
- [External programs: FFmpeg and Ghostscript](#external-programs-ffmpeg-and-ghostscript)
- [How the decoders are tested](#how-the-decoders-are-tested)
- [Hardened builds](#hardened-builds)
- [Recommendations for applications](#recommendations-for-applications)
- [Reporting a problem](#reporting-a-problem)

## Summary

Image viewers open files from anywhere: downloads, e-mail attachments, uploads. A picture
file is untrusted input, and decoders are a classic target for attacks. LoupeMediaBox is
built for this:

- **Nothing in a file is ever executed**: no scripts, no macros, no embedded programs.
- **A file cannot make the library open other files, network paths or URLs.**
- **A file cannot exhaust the memory**: sizes are checked before memory is reserved.
- **All picture decoders are the library's own code**, tested with a fuzzer under memory
  and undefined-behavior checkers, with every past finding replayed by the test suite.
- **The library never connects to a network** and sends nothing anywhere.
- **Release builds are hardened** against exploitation (stack protector, CET, RELRO, PIE,
  DEP/ASLR, Control Flow Guard).

## What a file can and cannot do

| A file may contain | What the library does with it |
|---|---|
| pixels, vectors, text | decodes and draws them |
| metadata (EXIF, XMP, ICC profiles, text fields, layer names) | treats it as plain data; it is never interpreted as code or markup |
| SVG `<script>`, event attributes (`onclick`, ...), `<foreignObject>` (HTML) | ignored |
| links to other files (SVG `<image>`, `.lmb` layer sources) | followed only under the rules below |
| a PostScript program (EPS, PDF) | run by Ghostscript in its safe mode, with a time limit |
| a playlist or a stream reference (for FFmpeg) | only local files are opened |

> Metadata is data: if your application puts EXIF fields, layer names or file names into
> HTML, a shell command, SQL or a script, escape them there. The library cannot know where
> the text ends up.

## Protection against specific attacks

**Memory exhaustion ("decompression bombs").** A file of a few bytes can claim a picture of
a billion pixels, or a GIF with millions of frames. Every decoder checks the claimed size
against the decode limits *before* reserving memory (one picture: 1 GiB by default; one
file: 2^32 pixels in total); compressed data inside files is unpacked only up to a fixed
size. See [Limits](limitations.md#size-limits).

**Buffer overflows and integer overflows.** Header values (width, height, offsets, lengths,
counts) are computed in 64 bits and checked before any write; doubles are clamped before
they are converted to integers. These are exactly the bugs a fuzzer finds, and every one
found was fixed and added to the test suite.

**Endless work ("algorithmic complexity" attacks).** Documents can be built to make a
renderer work for hours: deeply nested SVG groups, millions of tiny dashes, huge filter
areas, recursive `<use>` references, nested markers. The renderer has budgets for all of
these (see [Other built-in budgets](limitations.md#other-built-in-budgets)); recursive
references are detected; Ghostscript runs with a timeout.

**Credential leaks through network paths (Windows).** On Windows, merely *opening* a path
like `\\attacker.example\share\x.png` makes the system try to log in to that server with the
user's Windows account, sending a password hash. A document that names such a path would
leak it when opened. LoupeMediaBox never opens network or device paths named inside a file
(UNC paths, `\\?\` and `\\.\` paths, URLs); the check runs before any file system call, even
before checking whether the file exists.

**Reading other files through documents.** An SVG can reference pictures; a malicious one
could try `../../../home/user/.ssh/id_rsa` or `C:\Windows\...`. SVG references only reach
the SVG's own folder and below: no `..`, no absolute paths, no drive letters, no URLs.
`.lmb` documents name their layer files, but only local files are opened, and missing ones
become a warning.

**Blocking on special files.** Only regular files are read. A path that points to a FIFO,
a device or a socket is rejected, so a file name cannot make the program hang.

**Command injection.** External programs are started with an argument list, never through
a shell, so file names with spaces, quotes, `;` or `$( )` are passed as they are. File names
are handed to FFmpeg with the `file:` protocol prefix, so a name like `-i` or
`concat:a|b` stays a file name and is not taken as an option or a protocol.

**Temporary files.** Data from memory that has to go to an external program (a video
loaded from memory, a PDF page for Ghostscript, a HEIC picture for FFmpeg) goes into a
temporary file with a random name. The file is created new and exclusively, readable only by
its owner (an existing file or link of that name is never used), and deleted afterwards.

## External programs: FFmpeg and Ghostscript

FFmpeg and Ghostscript are large programs with their own history of security problems. The
library limits what they can do:

- **FFmpeg** is only allowed the `file` protocol (`protocol_whitelist=file`), for the
  libraries and the programs alike. A video or playlist cannot make it open network
  streams, other protocols or devices. Hardware decoding is off by default.
- **Ghostscript** runs with `-dSAFER` (no file access outside the given files, no
  commands), as a separate process with a 30-second limit per page.
- Both are optional. `LMB_FFMPEG=none` and `LMB_GHOSTSCRIPT=none` keep them out entirely;
  then no file can reach them. Keep them up to date when you ship them.

## How the decoders are tested

- All built-in decoders (JPEG, PNG, GIF, WebP, TIFF, BMP, PSD, SVG, fonts, ICC profiles,
  EXIF, ZIP/`.lmb`, deflate, and the others) are fuzzed with libFuzzer under AddressSanitizer
  and UndefinedBehaviorSanitizer: millions of mutated files per run.
- Every input that ever crashed or misbehaved is kept and replayed by the normal test
  suite on every build, so a fixed bug cannot come back unnoticed.
- The test suite also runs under AddressSanitizer/UBSan (the multithreaded parts were
  checked with ThreadSanitizer), and contains tests for each protection above (network paths, `..` references, FIFOs, option-like file
  names, private temporary files).
- The decoders are compared with reference implementations (libjpeg, libwebp, libpng via
  Pillow, librsvg, LittleCMS) on generated test files.

The tools are in the source tree (`tests/fuzz`, `tools/fuzz/run_fuzz.py`), so anyone can
run them.

## Hardened builds

Release builds enable, by default (`LMB_HARDENING`):

| Platform | Protection |
|---|---|
| Linux (GCC, Clang) | fortified libc calls (`_FORTIFY_SOURCE`), stack protector, Intel CET (shadow stack, indirect branch tracking), full RELRO, position-independent executable |
| Windows (MSVC) | Control Flow Guard, CET compatibility, DEP, ASLR |
| Windows (MinGW) | DEP, ASLR |

The core has no third-party dependencies, so there are no bundled libraries that could be
out of date.

## Recommendations for applications

- **Lower the decode limits** when files come from unknown sources, and on machines with
  little memory: `setDecodeLimits({.maxPixels = 64'000'000})`.
- **Leave Ghostscript out** (`LMB_GHOSTSCRIPT=none`) if your users don't need EPS or PDF.
- **Escape metadata** before putting it into HTML, shells or databases.
- **Load in the background if needed:** a very large picture takes a while to decode. Use
  `Image::load` on a worker thread and hand the result to `layer.setImage` on the UI thread.
- **Keep FFmpeg current** if you ship it with your application.
- **Run untrusted files in a separate process** if your application has high stakes (a
  server converting uploads): the library makes this easy because it needs no GUI
  (`lmb_render`, or the core without a widget).

## Reporting a problem

If you find a file that crashes the library, hangs it or makes it use far more memory than
the picture needs, please report it with the file (or a description of how it was made) and
the library version (`lmb_version()`). Crashes in decoders are treated as security bugs.
