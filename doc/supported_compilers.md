
# Compiler Support Roadmap

This document defines the compiler versions officially supported by rAthena and tracks the support lifecycle of their respective upstream projects and vendors.

The minimum supported version for each compiler family is indicated in its respective section and table below.

Our support policy primarily follows the upstream maintenance and support lifecycle of each compiler. Operating systems are considered relevant only insofar as they determine the availability of supported compiler toolchains.

## Support Status Definitions

### Status rAthena

- 🟢 **Supported:** The compiler meets the minimum requirements and is officially supported by rAthena.
- 🟡 **Deprecated:** Support is scheduled for removal. Existing compatibility may be retained temporarily.
- 🔴 **Not supported:** The compiler is below the minimum supported version or its support has been discontinued.

### Status upstream

Indicates the maintenance and support status according to the compiler vendor or upstream project.

Where no explicit end-of-life date is published, the last known release or applicable upstream release policy is referenced instead.

---

## GCC (GNU Compiler Collection)

GCC officially maintains multiple release branches simultaneously. Only release series listed as supported by the GCC project are considered actively maintained.

| Version | Status rAthena | Status upstream |
|---|---|---|
| GCC 16 | 🟢 Supported | Actively maintained. |
| GCC 15 | 🟢 Supported | Actively maintained. |
| GCC 14 | 🟢 Supported | Actively maintained. |
| GCC 13 | 🟡 Deprecated | EOL: September 11, 2026. GCC 13.5 was the final release. |
| GCC 12 and older | 🔴 Not supported | No longer listed as supported. |

---

## Clang / LLVM

LLVM follows a time-based release schedule, with major releases approximately every six months.

Unlike GCC, LLVM does not publish a fixed long-term support period or an explicit EOL date for each release series. Release branches receive bug-fix releases during their respective maintenance period.

| Version | Status rAthena | Status upstream |
|---|---|---|
| Clang 23.1 | 🟢 Supported | Current release series; actively maintained. |
| Clang 22.1 | 🟡 Deprecated | Superseded by LLVM 23.1. Last listed release: 22.1.8 (June 16, 2026). |
| Clang 21.1 and older | 🔴 Not supported | Older release series; no longer current. |

The upstream maintenance period is determined by the LLVM release schedule. No separate guaranteed EOL date is published for individual release branches.

---

## Apple Clang

Apple Clang is based on LLVM but uses Apple's own version numbering and distribution process.

Apple Clang versions must therefore be evaluated independently from upstream LLVM Clang versions. Their availability and updates are tied to Xcode releases.

| Version | Status rAthena | Status upstream |
|---|---|---|
| Apple Clang 17 | 🟢 Supported | Distributed and maintained as part of Apple's Xcode toolchain. No separate compiler EOL date published. |
| Apple Clang 16 | 🟡 Deprecated | Distributed and maintained as part of Apple's Xcode toolchain. No separate compiler EOL date published. |
| Apple Clang 15 and older | 🔴 Not supported | Older toolchain generations. |

---

## Microsoft Visual C++ (MSVC)

MSVC support follows Microsoft's Visual Studio servicing and product lifecycle.

The Visual Studio lifecycle is used as the reference for the corresponding compiler toolchain. Individual components may have separate servicing policies.

| Version | Status rAthena | Status upstream |
|---|---|---|
| Visual Studio 2026 (18.x) | 🟢 Supported | End of support: November 2027 (Modern Lifecycle). |
| Visual Studio 2026 LTSC 18.11 | 🟢 Supported | End of support: November 2028. |
| Visual Studio 2022 (17.14) | 🟢 Supported | End of support: January 14, 2032. |
| Visual Studio 2019 (16.11) | 🟢 Supported | End of support: April 11, 2029. |
| Visual Studio 2017 (15.9) | 🟡 Deprecated | End of support: April 14, 2027. |
| Visual Studio 2015 (14.0) | 🔴 Not supported | End of support: October 15, 2025. |

---

## Review Policy

Compiler support requirements are reviewed regularly, taking into account:

- Upstream end-of-life announcements.
- Availability of maintained compiler release branches.
- New major compiler releases.
- Compatibility requirements of the rAthena codebase.

When an upstream project discontinues support for a compiler version, its status in this document should be reviewed and updated accordingly.

The minimum supported compiler versions may be increased when older versions no longer provide a reasonable level of compatibility, maintenance or security.

**Last reviewed:** January 1, 2027
