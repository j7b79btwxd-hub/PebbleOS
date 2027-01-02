# Word file format (PBWL, version 1)

Word lists for keyboard prediction, made by the page in `tools/word_files` and read by
`pebble/apps/common/services/language_pack/words.c`. All numbers are little-endian, all sections start on a multiple of 4 bytes.

## Header (88 bytes)

| Offset | Type | Content |
| --- | --- | --- |
| 0 | char[4] | `PBWL` |
| 4 | u8 | Version, 1 |
| 5 | u8 | Header size, 88 |
| 6 | u8 | Words per block (8, 16 or 32) |
| 7 | u8 | 0 |
| 8 | char[8] | Locale, zero-padded, like `fr_CA` |
| 16 | char[32] | Name, UTF-8, zero-padded |
| 48 | u32 | Size of the whole file |
| 52 | u32 | CRC-32 of everything after the header (`pbl_crc32`, same as zlib) |
| 56 | u16 | Number of words, 65,535 at most |
| 58 | u16 | Number of blocks |
| 60 | u8 | Longest word, in bytes |
| 61 | u8 | Longest word, in digits |
| 62 | u8 | Shortcuts per start (P) |
| 63 | u8 | Longest start with digit shortcuts (D) |
| 64 | u8 | Longest start with letter shortcuts (L) |
| 65 | u8 | 0 |
| 66 | u16 | Number of entries in the letter table |
| 68 | u32 | Position of the letter table |
| 72 | u32 | Position of the index |
| 76 | u32 | Position of the shortcuts |
| 80 | u32 | Position of the words |
| 84 | u32 | Size of the words, in bytes |

## Letter table

One entry of 4 bytes for each character used in the file other than A-Z and a-z, sorted: u16 Unicode value, then char[2] with its plain letters.

- `é` gives `e`, `œ` gives `oe`, `ß` gives `ss`.
- An apostrophe or a hyphen gives two zero bytes: it is ignored.

The watch uses this table, so the firmware needs no accent rules of its own. A-Z become a-z.

## Words

Sorted by the phone keypad digits of the plain letters (as text, so `383` is before `3837`), then frequency from high to low, then UTF-8 bytes. A word's number is its place in this order, from 0.

Each word is:

1. u8: bytes shared with the start of the previous word. Always 0 for the first word of a block. It can stop in the middle of an accented letter.
2. u8: number of bytes that follow.
3. u8: frequency, 0 to 255.
4. The remaining bytes.

## Index

One u32 per block: where the block starts, counted from the start of the words.

## Shortcuts

Rows of P word numbers (u16), the best first, see [Ranking](#ranking). Empty places are `0xFFFF`.

1. Digit rows: starts of 1 digit (8 rows, 2 to 9), then 2 digits (64), up to D digits.
2. Letter rows: starts of 1 letter (26 rows), then 2 letters (676), up to L letters.

Row of `38`: 8 + (3 - 2) × 8 + (8 - 2) = 22.

## Searching

1. Start no longer than D or L: read its shortcut row, then each word from block `number / words per block`.
2. Longer: convert it to digits. Find the first block whose first word is not before these digits, by halves. Start one block earlier and read until the digits no longer match.
3. Letters typed: keep only the words whose plain letters start with them.
4. Automatic accents: if exactly one word has the same plain letters as what was typed, use it. If there are several, only suggest.

## Ranking

Highest score first, then lowest word number. The score is the frequency, plus for a complete word
(as many digits as typed):

- 1 or 2 typed: 40, except for words of several characters all in capitals, like `CB`. `22` gives `ça`
  before `cas`, and a rare short word does not push out the useful ones.
- 3 or more typed: 256, so complete words always come first.

The shortcuts are already in this order. The watch only needs the rule for longer searches.

## Inside a language pack (.pbl)

An app-size resource pack (table of 256 entries) with 32 entries:

| Entry | Content |
| --- | --- |
| 1 | A translation file with only the language and the name, so that the pack has a name in lists |
| 2 to 31 | Empty. 2 to 30 are the fonts of a normal language pack |
| 32 | The word file |

- The Pebble app installs such a pack. Tried on a Round 2.
- In slots 1 to 3, entry 32 can be read as a resource. Slot 0 maps fewer entries, so the firmware has to open that file itself.
- The pack can be chosen as a display language, which then shows English text.

## Choosing the words

Words with the same frequency are in alphabetical order in the Android lists. When the limit falls inside such a group, the page takes words evenly across it, so that the end of the alphabet is not lost.

Word counts above 255 are converted with `221 - 13 × ln(highest / count)`, fitted on the French lists.
