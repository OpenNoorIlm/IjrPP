# Python 3.14 standard library port status

The source list is `stdlib_python3_14.jsonl` (186 modules, alphabetical).
Each agent owns one third of the list and records its slice here.

## middle slice

Items 62-124 of the list (`gzip` .. `sched`).

### Ported (pure Ijr++, with tests)

| module | library | notes |
|---|---|---|
| ipaddress | `libraries/ipaddress` | IPv4 as 32-bit ints, IPv6 as 8-hextet arrays; parsers return result classes instead of raising |
| json | `libraries/json` | JsonValue trees (kind + text payload); numbers keep their literal text because `int` is 32-bit |
| mimetypes | `libraries/mimetypes` | representative subset of the standard extension table, encodings and suffix maps |
| netrc | `libraries/netrc` | lexer + parser over the file text; syntax errors are reported in the result class |
| operator | `libraries/operator` | generic operator functions; dynamic lookup objects are not expressible |
| posixpath | `libraries/posixpath` | pure path strings; splits return classes (tuple returns do not survive imports) |
| pprint | `libraries/pprint` | core width-aware array formatting; no dynamic repr dispatch |
| quopri | `libraries/quopri` | quoted-printable encode/decode (pure-Python algorithm) |
| reprlib | `libraries/reprlib` | Repr with size limits for str/int/arrays |
| sched | `libraries/sched` | Scheduler with a caller-owned clock, no threads |

### Already in `libraries/` (skipped)

- hashlib (63), heapq (64), html (66), math (82), random (117)

### Skipped, with reasons

- gzip (62): zlib-backed C compression plus file IO
- hmac (65): needs a hash digest; cross-importing `ijr::hashlib` is not allowed and duplicating a digest is out of scope
- http (67), imaplib (68), poplib (102): network protocols
- importlib (69), pkgutil (99), modulefinder (85), pyclbr (111), pydoc (112), pydoc_data (113), runpy (123): interpreter / import machinery or Python-source introspection
- inspect (70): interpreter introspection
- io (71), linecache (76), mailbox (80): OS streams and file IO
- itertools (73): a C extension in CPython 3.14 (no pure-Python source); the iterator protocol has no Ijr++ equivalent
- keyword (75): Python grammar keyword list (interpreter-specific)
- locale (77): OS locale database
- logging (78): IO, time, OS and threading infrastructure
- lzma (79): C extension (liblzma)
- marshal (81): CPython bytecode serialization
- mmap (84): OS memory mapping
- multiprocessing (86): processes and threads
- ntpath (88): Windows-only path flavour (drive letters, UNC); the portable path logic is in posixpath
- nturl2path (89): deprecated in 3.14; depends on urllib.parse and ntpath
- numbers (90): abstract base class machinery
- opcode (91): CPython bytecode details
- optparse (93): command-line parser tied to argv and process exit
- os (94), posix (103), pwd (109), resource (121): OS interfaces
- pathlib (95): filesystem-bound; its pure path logic overlaps posixpath
- pdb (96): interactive debugger (interpreter)
- pickle (97), pickletools (98): depend on the dynamic object model and import machinery
- platform (100): OS/CPU introspection
- plistlib (101): depends on pyexpat (C) and datetime
- profile (106), pstats (107): interpreter profiler and its statistics
- pty (108), readline (119), rlcompleter (122): OS terminals / GNU readline C extension
- py_compile (110): compiler machinery
- pyexpat (114): C extension (expat XML parser)
- queue (115): threading
- re (118): full regular-expression engine (out of scope; depends on sre_parse/sre_compile)

### Middle slice - batch 2 (previously skipped, now ported)

- re: a real backtracking engine (compiled to a SPLIT/JMP/SAVE VM with a step and depth limit). Supported: literals, `.`, classes and class escapes, `\d \w \s` and negations, groups (capturing and `(?:)`) and `|`, `* + ? {m} {m,} {m,n}` greedy and lazy, `^ $ \A \Z \b \B`, flags IGNORECASE/MULTILINE/DOTALL, findall/split/sub. Not ported: backreferences, lookaround, named groups, inline flags, Unicode classes, match-object API.
- logging: level constants and names, LogRecord, Formatter (`%(key)s`), Handler (collects formatted lines, optional echo), Logger (levels, handlers, log/debug/info/warning/error/critical). No threads, files, timers, config machinery.
- pathlib: POSIX `Path` value object (name/suffix/suffixes/stem/parent/parts/joinpath/`/`/with_name/with_suffix/with_stem/relative_to/ancestors). Filesystem methods not ported; invalid operations return an empty Path.
- hmac: HMAC per RFC 2104 with a generic digest function, HMAC-SHA256, constant-time compare. SHA-256 is embedded because libraries may not cross-import (no shared module root in the test harness).
- numbers: the numeric tower as marker classes + a name registry (register/unregister/level and is_number/is_complex/is_real/is_rational/is_integral), plus mixin helpers (floor/ceil/round/trunc/numerator/denominator/conjugate).
- keyword: Python keyword and soft-keyword lists, iskeyword/issoftkeyword/isidentifier.
- optparse: Option/OptionValues/OptionParser with store, store_true/false, store_const, append, count actions; string/int/float/choice types; `-f val`, `-fval`, `--opt=val`, `--opt val`, short clusters, unambiguous long prefixes, `--` terminator. Help formatting and exit-on-error are not ported (errors are reported in ParseResult).
- pickle: protocol-0 text format loader and dumper on PickleValue trees (stack machine with MARK/APPEND/SETITEM/SETITEMS/memo PUT/GET). Protocols 1-5, GLOBAL/class references, persistent ids and reduce are not ported.
- plistlib: XML property lists (string/integer/real/true/false/array/dict/data/date) with a small XML scanner, entity handling, base64 for data, and an emitter. The binary plist format and UID are not ported.

Nothing is left unported from this batch.
