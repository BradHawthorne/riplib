# RIPtel 3.1 help archive

**[Open the searchable offline library](RIPtel-Help.html)** · [Errata](ERRATA.md) · [Research notes](RESEARCH.md) · [Feature comparison](PARITY.md) · [Protocol specification](../spec/01-wire-format.md)

On GitHub, download the HTML file using **Download raw file** and open it in a browser. The single file contains all three books. It works without a network connection, WinHelp, or a running copy of RIPtel. Use the search box to filter topics and individual strings. Press Enter to jump to the first result. The text and internal links also work without JavaScript.

The text files below can be read directly on GitHub and searched with a text editor.

| Original | UTF-8 edition | What it contains |
| --- | --- | --- |
| RIPTEL.HLP | [User’s guide](RIPTEL.txt) | 155 named topics in file order, including the 37 keyboard shortcuts, macro tables, examples and licensing section |
| RIPSCRIP.HLP | [Driver reference strings](RIPSCRIP.txt) | 1,091 stored strings, including diagnostics, command names and internal helper names |
| MESSAGES.HLP | [Terminal messages](MESSAGES.txt) | 178 stored messages, prompts and tips |

## Reading paths

| Question | Start in the reader |
| --- | --- |
| How did a user inspect a live screen? | [Keyboard guide](RIPtel-Help.html#topic-27), [mouse field inspector](RIPtel-Help.html#topic-28), [host redraw](RIPtel-Help.html#topic-21) |
| Which text layouts were offered? | [Default font](RIPtel-Help.html#topic-4), [terminal emulation](RIPtel-Help.html#topic-66), [Tab navigation](RIPtel-Help.html#topic-152) |
| How did commands produce a reply? | [Command mode](RIPtel-Help.html#topic-88), [control characters](RIPtel-Help.html#topic-130), [popup lists](RIPtel-Help.html#topic-136) |
| Which variables had documented behavior? | [Text variables](RIPtel-Help.html#topic-137), [formatting](RIPtel-Help.html#topic-142), [lengths](RIPtel-Help.html#topic-143) |
| Where do the header record names come from? | [Driver index 214](RIPtel-Help.html#ripscrip-214) through [230](RIPtel-Help.html#ripscrip-230), [§12 D-48](../spec/12-dll-provenance.md) |

## Editorial scope

These are historical primary sources for software archaeology. Their wording, contradictions, spelling, obsolete contacts, and examples are preserved as found in the identified installation. All three source files match the PC Micro 3.1.01 package from June 2016. Their relationship to a factory 1997 distribution remains unverified. The separate [errata](ERRATA.md) explain known problems. For implemented behavior consult the [protocol documents](../spec/01-wire-format.md).

The reader reconstructs paragraph breaks, headings, tables, navigation and local topic links. It omits a repeated display title when it matches the topic title, keeps duplicate topics distinct, and preserves a stray fragment under a disclosure in the first topic. It does not recreate Help macros, binary formatting instructions, original hotspots, or viewer state. Sample instructions appear as inert text. A resource number is a zero-based index. Ranges share an offset. The adjacent hexadecimal number is the file offset. ␁ represents byte 01. The text exports trim trailing spaces. The HTML retains resource padding.

RIPtel and the original help text are copyright © 1996–97 TeleGrafix Communications, Inc. All rights reserved. [The guide’s original licensing section](RIPtel-Help.html#topic-59) includes Exhibit A. RIPlib’s source license does not relicense the archival text.

## Reproducing the edition

Use Python 3.10 or newer from the repository root with a local copy of the three files. The converter uses the standard library and only opens the named help files. It follows the WinHelp record chain and reads both offset tables. The normal command writes HTML, three text files and a ZIP to `build/riptel-help/`. The check command regenerates into a temporary directory, verifies internal links, compares topic characters after whitespace and format normalization, checks every resource value, and compares all four outputs with this directory.

~~~powershell
python scripts/riptel_help.py C:\RIPtel
python scripts/riptel_help.py C:\RIPtel --check
~~~

The converter targets this specific WinHelp layout and its two companion resources. Source SHA-256 digests identify the exact inputs.

~~~text
RIPTEL.HLP     ebf1e58682aa65177101fe1ab7acd4e29a6e14e3ca8e3d58a0417e06e2de6f2c
RIPSCRIP.HLP   54715ba0359a84caa21408d6c6fd4f047e3943cba8497da5e3ca8629c9effaa4
MESSAGES.HLP   57a2c940d0c0b1d8944e5f6a4f1adaa9daf5b10b2e9c563a831ab00fbff600ae
~~~
