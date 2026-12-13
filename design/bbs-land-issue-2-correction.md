# Follow-up to bbs-land issue #2

This note supersedes the August draft about [issue #2](https://github.com/bbs-land/remote-imaging-protocol/issues/2).
It compares the RIPtel 3.00.04 driver with the
[3.0 command reference at 2fb1772](https://github.com/bbs-land/remote-imaging-protocol/blob/2fb17724b6122a5ad5cd1df38b69b8cce3a7079f/version/3.0/ripscrip/9.0-command-reference.md).
The findings apply to that revision. A different protocol generation
can legitimately describe a different layout.

The [three-way crosswalk](../docs/riptel-crosswalk.md) retains all
116 reference entries, including 112 keyed opcodes and four names
without an assigned opcode. Of the 84 comparable numeric layouts,
69 agree at default field widths and **15 differ**. Twelve elided or
variable lists remain unverified. The remaining keyed rows lack a
comparable fixed numeric list or a matching driver opcode.

## Eight commands differ in total numeric width

The original finding about `|2s` applies to six switch commands.
Each driver record contains a one-digit selector and a two-digit
flags field. Slots 123 and 128 account for two other width differences.

| Command | Driver slot | Driver widths | Reference widths | Driver / reference total |
| --- | ---: | --- | --- | --- |
| `\|2A` SwitchPalette | 111 | `1 2` | `2` | 3 / 2 |
| `\|2B` SwitchButtonStyle | 112 | `1 2` | `2` | 3 / 2 |
| `\|2E` SwitchEnvironment | 114 | `1 2` | `2` | 3 / 2 |
| `\|2s` SwitchPort | 118 | `1 2` | `1 2 3` | 3 / 6 |
| `\|2T` SwitchTextWindow | 119 | `1 2` | `1 1` | 3 / 2 |
| `\|2Y` SwitchStyle | 121 | `1 2` | `1 1` | 3 / 2 |
| `\|3e` Baud emulation | 123 | `2` | `4` | 2 / 4 |
| `\|9U` Begin encoded stream | 128 | `2 4` | `2 8` | 6 / 10 |

The 35-scene inventory has two examples of `|2s`. Both use three
digits (`!|2s000`, `!|2s100`). A decoder expecting six digits may
reject the command or read past its delimiter. The effect depends on
how it handles framing.
RIPlib previously read four digits for `|3e` when available. It now
reads the single two-digit argument recorded at slot 123.

## Seven commands divide the same width differently

`XY` uses the negotiated coordinate width. Totals below assume its
default of two digits. ESC denotes the byte 0x1B. The driver passes
trailing strings separately from the numeric array.

| Command | Driver widths | Reference widths | Total |
| --- | --- | --- | ---: |
| `\|1I` | `XY XY 1 1 1 1 1` | `XY XY 2 1 1 1` | 9 |
| `\|1M` | `2 XY XY XY XY 1 1 2 3` | `2 XY XY XY XY 1 1 5` | 17 |
| `\|1R` | `2 6` | `8` | 8 |
| `\|1T` | `XY XY XY XY 1 1` | `XY XY XY XY 2` | 10 |
| `\|1w` | `1 3` | `4` | 4 |
| `\|2W` | `1 XY XY XY XY 2 2` | `1 XY XY XY XY 4` | 13 |
| `\|9ESC` | `1 1 2 2 2` | `1 1 2 4` | 8 |

Three examples illustrate why the distinction matters.

- `|1I` uses a reserved digit followed by a mode digit. The driver
  reads mode from `args[3]`. Combining the two digits gives the
  same numeric value only when the first digit, `args[2]`, is zero.
- `|1M` has separate `clk` and `clr` digits, as the reference states.
  RIPtel 3.x reads a two-digit hotkey from the first two of the five
  digits reserved in 1.54. Three reserved digits follow. At the default coordinate
  width, the text offset stays at 17. See [§3.2](../docs/spec/03-level1-interactive.md).
- `|1T` checks the column and article independently. The tail `31`
  defines column 3 of article 1. Both selectors affect text flow.
  The separate `|1A` command selects an article. Slot 86 names it
  `RIP_SelectArticle` and records two digits plus four reserved digits.

## Reproduction and limits

The [audit report](../docs/crosswalk-audit.md#reproduction-and-validation)
lists the comparison commands. The [dispatch table](../docs/spec/13-dll-command-table.md)
records the 129 rows and their literal level prefixes. Reading those
prefixes brought the Level 9 differences into the comparison.

The comparison concerns the reference's field lists. It makes no
claim about an upstream implementation. A record alone also cannot
establish behavior. For example, the driver handler for `|F` returns
immediately while RIPlib implements the historical flood-fill command.
