# CTF Pwn Archive

An exploit-focused index of every solved pwn challenge in this archive, organised the same way as [Kernel-Exploit-Dojo](https://github.com/mito753/Kernel-Exploit-Dojo): each entry names the **bug**, the **primitive** it gives you, and the **final technique** used to pop a shell / read the flag. Pick a challenge by reading its row and you know the vulnerability class and exploitation route before opening the files.

**Coverage:** 162 challenges across 3 years and 72 CTF events.

## Sections

- [Stack Pwn](#stack)
- [Heap Pwn](#heap)
- [Kernel Pwn](#kernel)
- [V8 / Browser Pwn](#v8)
- [Other / Misc](#other)

## Notation

- `ret2win` / `ret2libc` / `ret2system` — return-address overwrite to a win function / libc / `system()`.
- `SROP` — Sigreturn-Oriented Programming; `ORW` — open / read / write (seccomp-safe flag read).
- `FSOP` — FILE Stream Oriented Programming (glibc `_IO_*` / vtable hijack).
- `__free_hook`, `_IO_list_all`, `global_max_fast` — glibc allocator / stdio hooks.
- `modprobe_path`, `commit_creds(&init_cred)` — Linux kernel privilege-escalation targets.
- `addrOf` / `fakeObj` — V8 exploitation primitives for arbitrary read/write; `WASM RWX` — run shellcode via a WebAssembly code region.

<a id="stack"></a>
## Stack Pwn (85 challenges)

| Year | CTF | Challenge | Bug | Primitive | Final Technique |
| --- | --- | --- | --- | --- | --- |
| 2025 | LIT CTF 2025 | [no nonsesnse](2025/LIT%20CTF%202025/README.md) | bof | .dynstr strstr overwrite | system |
| 2025 | World Wide CTF 2025 | [Arm World](2025/World%20Wide%20CTF%202025/README.md) | bof (aarch64) | register control via gadgets | system |
| 2025 | TFC CTF 2025 | [mucusky](2025/TFC%20CTF%202025/README.md) | bof (em_csky) | fixed RWX stack + leak | shellcode |
| 2025 | Pragyan CTF 2025 | [Size Doesn't Matter](2025/Pragyan%20CTF%202025/README.md) | bof (length-controlled syscall) | SROP | execve |
| 2025 | Cyber Apocalypse CTF 2025 Tales from Eldoria | [Quack quack](2025/Cyber%20Apocalypse%20CTF%202025%20Tales%20from%20Eldoria/README.md) | bof + canary | canary leak | ret2win |
| 2024 | THJCC CTF 2024 winter | [The Best Anime](2024/THJCC%20CTF%202024%20winter/README.md) | bof + canary | canary leak + BSS write | ORW |
| 2025 | BYUCTF 2025 | [MIPS](2025/BYUCTF%202025/README.md) | bof + canary (MIPS) | canary + libc leak | ret2win |
| 2025 | LINE CTF 2025 | [Broken](2025/LINE%20CTF%202025/README.md) | bof + custom canary | canary + libc leak | ret2libc (_start -> system) |
| 2024 | UrmiaCTF 2024 | [Look Up](2024/UrmiaCTF%202024/README.md) | bof + PIE | address leak (length overflow) | ret2win |
| 2024 | THJCC CTF 2024 winter | [Infinite Recursion](2024/THJCC%20CTF%202024%20winter/README.md) | bof in recursion | ret overwrite | ret2win |
| 2026 | LA CTF 2026 | [adventure](2026/LA%20CTF%202026/README.md) | buffer overflow | leak (board/printf) + pivot | ret2system |
| 2025 | BITSCTF 2025 | [BabyPWN](2025/BITSCTF%202025/README.md) | buffer overflow | jmp rax | shellcode |
| 2025 | DawgCTF 2025 | [Clobber](2025/DawgCTF%202025/README.md) | buffer overflow | ret2gets leak | ret2system |
| 2025 | Cyber Apocalypse CTF 2025 Tales from Eldoria | [Contractor](2025/Cyber%20Apocalypse%20CTF%202025%20Tales%20from%20Eldoria/README.md) | buffer overflow | printf leak | ret2win |
| 2024 | H7CTF 2024 | [Crack](2024/H7CTF%202024/README.md) | buffer overflow | ret overwrite | ret2win (multi-arg) |
| 2025 | Cyber Apocalypse CTF 2025 Tales from Eldoria | [Crossbow](2025/Cyber%20Apocalypse%20CTF%202025%20Tales%20from%20Eldoria/README.md) | buffer overflow | syscall gadget | ORW |
| 2025 | WolvCTF 2025 | [DryWall](2025/WolvCTF%202025/README.md) | buffer overflow | libc (GOT) + stack (environ) leak | ORW |
| 2025 | Pragyan CTF 2025 | [Dupocalypse](2025/Pragyan%20CTF%202025/README.md) | buffer overflow | stack pivot + ret2csu | write flag to socket |
| 2025 | World Wide CTF 2025 | [Giggity Ropity Goo](2025/World%20Wide%20CTF%202025/README.md) | buffer overflow | stack pivot + SROP + GOT overwrite | execve (syscall) |
| 2025 | K17 CTF | [into the void](2025/K17%20CTF/README.md) | buffer overflow | stack pivot to .bss + SROP | execve |
| 2025 | Cyber Apocalypse CTF 2025 Tales from Eldoria | [Laconic](2025/Cyber%20Apocalypse%20CTF%202025%20Tales%20from%20Eldoria/README.md) | buffer overflow | SROP | execve (no newline) |
| 2024 | niteCTF 2024 | [Mixed Signals](2024/niteCTF%202024/README.md) | buffer overflow | SROP | sendfile (ORW) |
| 2024 | PatriotCTF 2024 | [Not So Shrimple Is It](2024/PatriotCTF%202024/README.md) | buffer overflow | ret overwrite (+5 offset) | ret2win |
| 2025 | QnQSec CTF 2025 | [notez](2025/QnQSec%20CTF%202025/README.md) | buffer overflow | SROP | execve |
| 2025 | Iran Tech Olympics CTF 2025 | [pearls](2025/Iran%20Tech%20Olympics%20CTF%202025/README.md) | buffer overflow | ret2gets (stdlock leak) | ret2system |
| 2024 | 1337UpCTF | [Retro2Win](2024/1337UpCTF/README.md) | buffer overflow | return-address overwrite | ret2win |
| 2024 | BuckeyeCTF 2024 | [runaway0](2024/BuckeyeCTF%202024/pwn/README.md) | buffer overflow | ret overwrite / cmd injection | shell |
| 2024 | BuckeyeCTF 2024 | [runaway2](2024/BuckeyeCTF%202024/pwn/README.md) | buffer overflow | ret overwrite | ret2win |
| 2024 | USCCTF 2024 | [Portal](2024/USCCTF%202024/README.md) | buffer overflow (32-bit) | ret overwrite | ret2win |
| 2024 | BuckeyeCTF 2024 | [runaway1](2024/BuckeyeCTF%202024/pwn/README.md) | buffer overflow (32-bit) | ret overwrite | ret2win (32-bit) |
| 2024 | BuckeyeCTF 2024 | [runaway3](2024/BuckeyeCTF%202024/pwn/README.md) | buffer overflow + format string | canary leak | ret2win |
| 2024 | BuckeyeCTF 2024 | [color](2024/BuckeyeCTF%202024/pwn/README.md) | buffer overwrite | value overwrite | win flag |
| 2024 | No Hack No CTF 2024 | [dof](2024/No%20Hack%20No%20CTF%202024/README.md) | buffer overwrite | variable overwrite | win flag |
| 2025 | BuckeyeCTF 2025 | [Guessing Game](2025/BuckeyeCTF%202025/README.md) | canary brute-force | canary leak (binary search) | ret2libc |
| 2024 | USCCTF 2024 | [Readers](2024/USCCTF%202024/README.md) | custom canary | canary brute-force | ret2win |
| 2025 | TJCTF 2025 | [buggy](2025/TJCTF%202025/README.md) | format string | ret leak + overwrite | shellcode |
| 2024 | 1337UpCTF | [Floormat Mega Sale](2024/1337UpCTF/README.md) | format string | arbitrary write | overwrite check variable |
| 2025 | BYUCTF 2025 | [Goat](2025/BYUCTF%202025/README.md) | format string | GOT overwrite (2-byte) | printf -> system |
| 2025 | Nullcon Goa HackIM 2025 CTF | [hateful](2025/Nullcon%20Goa%20HackIM%202025%20CTF/README.md) | format string | libc leak | ret2libc |
| 2025 | Pearl CTF | [Mr. %ROPOT%](2025/Pearl%20CTF/README.md) | format string | stack/libc leak | ret2system |
| 2024 | niteCTF 2024 | [Print The Gifts](2024/niteCTF%202024/README.md) | format string | libc leak | ret2libc |
| 2024 | H7CTF 2024 | [Questionaire](2024/H7CTF%202024/README.md) | format string | leak | flag leak |
| 2025 | b01lers CTF 2025 | [scanner](2025/b01lers%20CTF%202025/README.md) | format string | stdout ptr -> libc/stack leak | ret2system |
| 2025 | niteCTF 2025 | [NiteBus](2025/niteCTF%202025/README.md) | format string (aarch64) | stack leak + ret overwrite | execve syscall (ROP) |
| 2025 | WHY2025 CTF | [Simple AI Bot](2025/WHY2025%20CTF/README.md) | format string (blind) | remote binary dump | flag from reversed binary |
| 2025 | RITSEC CTF 2025 | [Hashmatch](2025/RITSEC%20CTF%202025/README.md) | format string (fprintf) | write /bin/sh to bss | ret2system |
| 2025 | PwnMe CTF Quals 2025 | [NoPrint](2025/PwnMe%20CTF%20Quals%202025/README.md) | format string (fprintf, no print) | restricted write | ret-address overwrite |
| 2025 | LIT CTF 2025 | [stillestprintf](2025/LIT%20CTF%202025/README.md) | format string (single, no output) | ret-address overwrite | ret2main -> ret2system |
| 2025 | b01lers CTF 2025 | [guessguesswhosstack](2025/b01lers%20CTF%202025/README.md) | format string (www2) | mangle overwrite -> fake TLS dtor | system |
| 2024 | Affrica BattleCTF2024 | [NTcrack](2024/Affrica%20BattleCTF2024/README.md) | format string + bof | libc leak + ret overwrite | ret2libc |
| 2025 | BackdoorCTF 2025 | [Lolimancer](2025/BackdoorCTF%202025/README.md) | format string + bof + canary | libc/stack/canary leak | ret2system |
| 2025 | StackSmash CTF | [Super Jumpio Kart](2025/StackSmash%20CTF/README.md) | format string + bof + canary | canary/libc leak | ret2system |
| 2024 | UrmiaCTF 2024 | [Orange](2024/UrmiaCTF%202024/README.md) | format string + canary | canary leak | shellcode |
| 2025 | Dreamhack CTF Season 7 Round #2 (Div. 2) | [xrop](2025/Dreamhack%20CTF%20Season%207%20Round%20%232%20%28Div.%202%29/README.md) | format string + canary + bof | libc/canary leak | ret2libc |
| 2025 | K!nd4SUS CTF 2025 | [En(d)less behaviour](2025/K%21nd4SUS%20CTF%202025/README.md) | format string + integer overflow | counter bypass | ret2system |
| 2025 | Securinets CTF Quals 2025 | [V-tables](2025/Securinets%20CTF%20Quals%202025/README.md) | FSOP | vtable overwrite | libc_codecvt_out / FSOP |
| 2025 | BlackHat MEA CTF Qualification 2025 | [File101](2025/BlackHat%20MEA%20CTF%20Qualification%202025/README.md) | FSOP (stdout flag overwrite) | libc leak via stdout | FSOP hijack _IO_flush_all |
| 2025 | BYUCTF 2025 | [Game of Yap](2025/BYUCTF%202025/README.md) | info leak (yap+8) | libc leak + rdi/rsi setup | ret2system |
| 2024 | IERAE-CTF 2024 | [This is a warmup](2024/IERAE-CTF%202024/README.md) | integer overflow | overflow | crash -> flag |
| 2025 | SECCON CTF 14 Quals | [Gachiarray](2025/SECCON%20CTF%2014%20Quals/README.md) | integer overflow (MAX_INT+1) | GOT overwrite + www | fprintf->gets + FSOP stderr exit |
| 2024 | BuckeyeCTF 2024 | [calc](2024/BuckeyeCTF%202024/pwn/README.md) | integer overflow + bof | canary leak (pi func) | ret2win |
| 2025 | StackSmash CTF | [Its A Me Jumpio](2025/StackSmash%20CTF/README.md) | integer underflow | negative amount | buy flag |
| 2024 | No Hack No CTF 2024 | [fishbabys library](2024/No%20Hack%20No%20CTF%202024/README.md) | logic (filename input) | open arbitrary file | read flag |
| 2025 | Cyber Apocalypse CTF 2025 Tales from Eldoria | [Blessing](2025/Cyber%20Apocalypse%20CTF%202025%20Tales%20from%20Eldoria/README.md) | logic (malloc size) | variable overwrite | win flag |
| 2025 | RITSEC CTF 2025 | [Bit Burger](2025/RITSEC%20CTF%202025/README.md) | logic (rdx control) | rdx byte control | indirect call |
| 2024 | HeroCTFv6 | [Bankrupt](2024/HeroCTFv6/README.md) | logic error | state manipulation | flag |
| 2024 | IERAE-CTF 2024 | [Copy & Waste](2024/IERAE-CTF%202024/README.md) | logic error | crash | flag leak on crash |
| 2024 | No Hack No CTF 2024 | [grading system](2024/No%20Hack%20No%20CTF%202024/README.md) | logic error | state manipulation | flag |
| 2025 | VuwCTF 2025 | [Kiwiphone](2025/VuwCTF%202025/README.md) | OOB (phone number) | stack/libc leak | ret-address overwrite |
| 2025 | LIT CTF 2025 | [the mound](2025/LIT%20CTF%202025/README.md) | OOB index | arbitrary write | TLS dtor (exit) |
| 2024 | 1337UpCTF | [Rigged Slot Machine 2](2024/1337UpCTF/README.md) | out-of-bounds overwrite | value overwrite | win flag |
| 2025 | Nullcon Goa HackIM 2025 CTF | [Mr Unlucky](2025/Nullcon%20Goa%20HackIM%202025%20CTF/README.md) | predictable PRNG (srand) | value guess | win flag |
| 2024 | Affrica BattleCTF2024 | [Sweet Game](2024/Affrica%20BattleCTF2024/README.md) | predictable PRNG (srand) | guess bypass + shellcode | ORW (openat + sendfile) |
| 2025 | TRX CTF 2025 | [Canon Event](2025/TRX%20CTF%202025/README.md) | ptrace + shellcode + seccomp | seccomp bypass via ptrace | ORW |
| 2025 | K17 CTF | [holes](2025/K17%20CTF/README.md) | remote patching | NX disable + printf->jmp rsi | shellcode execve |
| 2024 | No Hack No CTF 2024 | [Slime Machine Challenge](2024/No%20Hack%20No%20CTF%202024/README.md) | ret overwrite (heap+stack) | ret2libc chain | ret2libc |
| 2025 | TRX CTF 2025 | [Virtual Insanity](2025/TRX%20CTF%202025/README.md) | ret2win + PIE | vsyscall fixed ret | ret2win (1-byte overwrite) |
| 2025 | N0PSctf | [pwnfield](2025/N0PSctf/README.md) | shellcode (misaligned) | shellcode chain (je/jne) | read + jmp rsi -> shell |
| 2024 | No Hack No CTF 2024 | [filtered](2024/No%20Hack%20No%20CTF%202024/README.md) | shellcode (printable-only) | shellcode exec | execve |
| 2025 | BackdoorCTF 2025 | [Gamble](2025/BackdoorCTF%202025/README.md) | srand predictable + fmtstr + bof | login/balance bypass | ret2system |
| 2025 | EHAX CTF 2025 | [Cash Memo](2025/EHAX%20CTF%202025/README.md) | stack leak (environ) | stack address leak | stack overwrite -> shell |
| 2025 | LA CTF 2025 | [minecraft](2025/LA%20CTF%202025/README.md) | stack pivot | GOT overwrite | setvbuf -> gets (stdout) |
| 2025 | BrunnerCTF 2025 | [Obligatory Heap](2025/BrunnerCTF%202025/README.md) | stack pivot + FSOP | leak + pivot to input | FSOP exit |
| 2025 | PwnMe CTF Quals 2025 | [Eistein](2025/PwnMe%20CTF%20Quals%202025/README.md) | stdout write_ptr overwrite | stack leak | one gadget |
| 2025 | Pragyan CTF 2025 | [Intresting](2025/Pragyan%20CTF%202025/README.md) | upx + format string + canary | libc/canary leak | ret2libc |

[Back to top](#ctf-pwn-archive)

<a id="heap"></a>
## Heap Pwn (47 challenges)

| Year | CTF | Challenge | Bug | Primitive | Final Technique |
| --- | --- | --- | --- | --- | --- |
| 2026 | 0xFUN CTF 2026 | [67](2026/0xFUN%20CTF%202026/README.md) | double free (no null) | house of botcake | FSOP (_IO_list_all) exit |
| 2026 | LA CTF 2026 | [ourukla](2026/LA%20CTF%202026/README.md) | double free (no null) | unsorted bin + tcache poisoning | FSOP (stderr) exit |
| 2025 | SECCON CTF 14 Quals | [Cursed ST](2025/SECCON%20CTF%2014%20Quals/README.md) | fake chunk / tcache | unsorted bin libc leak | hijack exit TLS dtor |
| 2025 | WolvCTF 2025 | [Take Note](2025/WolvCTF%202025/README.md) | format string + heap | fake fp -> _IO_list_all | FSOP |
| 2025 | StackSmash CTF | [Jumpio Love Letter](2025/StackSmash%20CTF/README.md) | format string + heap overflow | fp vtable overwrite | FSOP (fclose) |
| 2025 | niteCTF 2025 | [beating yellow king with musl in ng+](2025/niteCTF%202025/README.md) | format string + musl | stderr FSOP | FSOP exit |
| 2025 | Nullcon Goa HackIM 2025 CTF | [hateful2](2025/Nullcon%20Goa%20HackIM%202025%20CTF/README.md) | FSOP (stdout) | stdout libc leak | FSOP |
| 2024 | niteCTF 2024 | [Chaterine](2024/niteCTF%202024/README.md) | heap (newer libc, tcache mangle) + fmtstr | heap pointer overwrite | arbitrary write (mangle bypass) |
| 2025 | VuwCTF 2025 | [Idempotence](2025/VuwCTF%202025/README.md) | heap (restricted) | heap manipulation | flag |
| 2025 | smileyCTF 2025 | [limit](2025/smileyCTF%202025/README.md) | heap CRUD + off-by-one | unsafe unlink + tcache poisoning | FSOP stdout |
| 2025 | TPCTF 2025 | [EzDB](2025/TPCTF%202025/README.md) | heap overflow | tcache leak + stderr | FSOP (stderr) |
| 2025 | Nullcon Berlin HackIM 2025 CTF | [Fotispy 5](2025/Nullcon%20Berlin%20HackIM%202025%20CTF/README.md) | heap overflow | fastbin dup -> malloc_hook | one gadget |
| 2024 | HeroCTFv6 | [HeapPie](2024/HeroCTFv6/README.md) | heap overflow | function pointer overwrite | call win |
| 2025 | CrewCTF 2025 | [heeap banging](2025/CrewCTF%202025/README.md) | heap overflow | fastbin attack -> global_max_fast + environ | __free_hook -> system |
| 2024 | niteCTF 2024 | [Hook The World](2024/niteCTF%202024/README.md) | heap overflow | tcache size overwrite -> libc leak | __free_hook |
| 2025 | UMDCTF 2025 | [one write](2025/UMDCTF%202025/README.md) | heap overflow | unsafe unlink -> GOT | free -> system |
| 2024 | Wargames.MY CTF 2024 | [screenwriter](2024/Wargames.MY%20CTF%202024/README.md) | heap overflow | fread stdout leak | FSOP |
| 2024 | IronCTF 2024 | [SimpleNotes](2024/IronCTF%202024/README.md) | heap overflow | __free_hook overwrite | system |
| 2026 | LA CTF 2026 | [tcademy](2026/LA%20CTF%202026/README.md) | heap overflow | fake chunk size + tcache poisoning | FSOP (stderr) exit |
| 2024 | 1337UpCTF | [UAP](2024/1337UpCTF/README.md) | heap overflow | function pointer overwrite | win flag |
| 2025 | LakeCTF Quals 25-26 | [Unlink This](2025/LakeCTF%20Quals%2025-26/README.md) | heap overflow | unlink -> libc/elf leak + fake struct | RIP control (read gadget) |
| 2025 | TJCTF 2025 | [linked](2025/TJCTF%202025/README.md) | heap overflow (cur->next) | GOT overwrite | puts -> system |
| 2025 | Pragyan CTF 2025 | [The Heap of the Brave](2025/Pragyan%20CTF%202025/README.md) | heap overflow (size) | size overwrite | win flag |
| 2025 | CPCTF 2025 | [tasks](2025/CPCTF%202025/README.md) | heap UAF | GOT overwrite (atoi) | system(/bin/sh) |
| 2025 | N0PSctf | [Under Attack](2025/N0PSctf/README.md) | heap UAF (7-slot CRUD) | unsorted bin libc leak + heap write | ret2system (pivot rsp to heap) |
| 2025 | TRX CTF 2025 | [Free The Monster](2025/TRX%20CTF%202025/README.md) | house of botcake (fixed size) | double free fake chunk + environ leak | ret2libc |
| 2025 | TSCCTF 2025 | [no view](2025/TSCCTF%202025/noview%20%28Up%20Solved%29/README.md) | house of botcake (leakless) | stdout FSOP | FSOP stdout |
| 2025 | QnQSec CTF 2025 | [malloc wrapper part 1](2025/QnQSec%20CTF%202025/README.md) | integer overflow + heap OOB | CACHE struct overwrite + ret | ret2system |
| 2025 | BrunnerCTF 2025 | [Recipe Storage](2025/BrunnerCTF%202025/README.md) | off-by-one | overlapping chunk + fake fp | FSOP (_IO_list_all) exit |
| 2025 | StackSmash CTF | [Refreshments](2025/StackSmash%20CTF/README.md) | off-by-one | overlapping chunk + house of orange + unsorted bin attack | FSOP |
| 2025 | BackdoorCTF 2025 | [The Last Duel](2025/BackdoorCTF%202025/README.md) | off-by-one | fastbin -> libc + tcache poisoning | FSOP (stderr) via exit |
| 2025 | BackdoorCTF 2025 | [Santa's Workshop](2025/BackdoorCTF%202025/README.md) | off-by-one (null byte) | unsafe unlink -> overlapping chunk | overwrite secret |
| 2026 | 0xFUN CTF 2026 | [67 revenge](2026/0xFUN%20CTF%202026/README.md) | off-by-one (null) | unsafe unlink + heap overflow + setcontext | FSOP stderr exit -> ORW |
| 2025 | Nullcon Berlin HackIM 2025 CTF | [Fotispy 4](2025/Nullcon%20Berlin%20HackIM%202025%20CTF/README.md) | off-by-one (null) | unsafe unlink + GOT overwrite | free -> system |
| 2025 | WatCTF F25 | [person-tracker](2025/WatCTF%20F25/README.md) | off-by-one (null) | fake next ptr to flag | read flag |
| 2025 | Nullcon Berlin HackIM 2025 CTF | [Fotispy 7](2025/Nullcon%20Berlin%20HackIM%202025%20CTF/README.md) | off-by-one (null) + heap overflow | unsafe unlink + tcache poisoning | FSOP (stderr) exit |
| 2025 | BlitzCTF | [Safe Note](2025/BlitzCTF/README.md) | off-by-one (null) + unsafe unlink | overlapping chunk + tcache poisoning + environ leak | ORW (seccomp) |
| 2025 | Cyber Apocalypse CTF 2025 Tales from Eldoria | [Strategist](2025/Cyber%20Apocalypse%20CTF%202025%20Tales%20from%20Eldoria/README.md) | off-by-one (strlen) | size overwrite -> heap overflow | __free_hook |
| 2025 | cornCTF 2025 | [poisoned bank](2025/cornCTF%202025/README.md) | off-by-one + UAF | tcache poisoning + stack leak | ret-address overwrite |
| 2025 | BlackHat MEA CTF Qualification 2025 | [calc](2025/BlackHat%20MEA%20CTF%20Qualification%202025/README.md) | OOB | unsorted bin libc leak + fp overwrite | system |
| 2025 | Nullcon Berlin HackIM 2025 CTF | [Fotispy 3](2025/Nullcon%20Berlin%20HackIM%202025%20CTF/README.md) | OOB | heap/libc/elf leak + GOT overwrite | realpath -> system |
| 2025 | SwampCTF 2025 | [Notecard](2025/SwampCTF%202025/README.md) | OOB | fake GOT table + negative index | puts -> system |
| 2025 | K!nd4SUS CTF 2025 | [Vector Madness](2025/K%21nd4SUS%20CTF%202025/README.md) | OOB | leak + stack overwrite | ORW (seccomp) |
| 2025 | BuckeyeCTF 2025 | [iloverust](2025/BuckeyeCTF%202025/README.md) | OOB + double free | house of botcake | GOT free -> system |
| 2024 | 1337UpCTF | [Notepad](2024/1337UpCTF/README.md) | tcache poisoning | heap write | overwrite key variable |
| 2025 | KalmarCTF 2025 | [Merger](2025/KalmarCTF%202025/README.md) | top chunk / tcache | libc leak + stdout | FSOP stdout |
| 2025 | Iran Tech Olympics CTF 2025 | [account management](2025/Iran%20Tech%20Olympics%20CTF%202025/README.md) | UAF | arbitrary write/read (ptr overwrite) | ORW (getdents + seccomp) |

[Back to top](#ctf-pwn-archive)

<a id="kernel"></a>
## Kernel Pwn (12 challenges)

| Year | CTF | Challenge | Bug | Primitive | Final Technique |
| --- | --- | --- | --- | --- | --- |
| 2025 | smileyCTF 2025 | [blargh](2025/smileyCTF%202025/README.md) | cred struct (aar) | set->write arbitrary write | privilege escalation (cred) |
| 2025 | WHY2025 CTF | [FirstWorldProblem](2025/WHY2025%20CTF/README.md) | kernel format string (%i/%px/%pfw) | kbase leak + RIP control | modprobe_path overwrite |
| 2025 | NexHunt CTF | [below](2025/NexHunt%20CTF/README.md) | kernel heap UAF (free ptr) | kbase leak + overwrite | modprobe_path |
| 2024 | 1337UpCTF | [Baby Kernel](2024/1337UpCTF/README.md) | kernel stack buffer overflow | kernel RIP control | ret2usr |
| 2025 | NahamCon CTF 2025 | [The Jumps](2025/NahamCon%20CTF%202025/README.md) | kernel stack overflow (proc write) | canary + kbase leak, RIP control | modprobe_path overwrite |
| 2025 | TsukuCTF 2025 | [new era](2025/TsukuCTF%202025/README.md) | page jacking / cross-cache | pipe_buffer reclaim | root (cross-cache) |
| 2025 | TsukuCTF 2025 | [xcache](2025/TsukuCTF%202025/README.md) | seq_ops / cross-cache | op->start overwrite | root |
| 2025 | TsukuCTF 2025 | [easy kernel](2025/TsukuCTF%202025/README.md) | seq_ops UAF (0x20) | op->start overwrite -> RIP | commit_creds |
| 2026 | 0xFUN CTF 2026 | [phantom](2026/0xFUN%20CTF%202026/README.md) | stale mmap UAF (page) | PTE page reclaim -> arbitrary PFN | modprobe_path overwrite |
| 2026 | niteCTF 2026 | [opalfs](2026/niteCTF%202026/README.md) | UAF (cross-cache rbtree) | timerfd_ctx reclaim -> KASLR + msg_msg -> fake bpf_prog | ret2eBPF -> commit_creds(&init_cred) |
| 2025 | UIUCTF 2025 | [Baby Kernel](2025/UIUCTF%202025/README.md) | UAF (single alloc) | tty struct reclaim + kernel stack pivot | commit_creds |
| 2026 | niteCTF 2026 | [tiny_knight](2026/niteCTF%202026/README.md) | UAF / double free | page jacking (shutdown) / pipe_buffer | modprobe_path (intended) |

[Back to top](#ctf-pwn-archive)

<a id="v8"></a>
## V8 / Browser Pwn (4 challenges)

| Year | CTF | Challenge | Bug | Primitive | Final Technique |
| --- | --- | --- | --- | --- | --- |
| 2025 | Infobahn CTF 2025 | [The Butterfly Effect](2025/Infobahn%20CTF%202025/README.md) | off-by-one / bit flip | addrOf + fakeObj (arb rw) | WASM RWX shellcode |
| 2025 | RSTCON 2025 CTF | [optimization](2025/RSTCON%202025%20CTF/README.md) | OOB (length -1) | addrOf + fakeObj (arb rw) | WASM RWX shellcode |
| 2025 | Null CTF 2025 | [reloc8](2025/Null%20CTF%202025/README.md) | OOB + TOCTOU | addrOf + fakeObj (arb rw) | WASM RWX shellcode |
| 2025 | NexHunt CTF | [VowBreaker](2025/NexHunt%20CTF/README.md) | type confusion | addrOf + fakeObj (arb rw) | WASM RWX shellcode |

[Back to top](#ctf-pwn-archive)

<a id="other"></a>
## Other / Misc (Rust · Go · VM · Crypto · Web) (14 challenges)

| Year | CTF | Challenge | Bug | Primitive | Final Technique |
| --- | --- | --- | --- | --- | --- |
| 2025 | Dreamhack CTF Season 7 Round #2 (Div. 2) | [Affe!n](2025/Dreamhack%20CTF%20Season%207%20Round%20%232%20%28Div.%202%29/README.md) | Crypto — brute force | — | recover flag |
| 2025 | WHY2025 CTF | [somkracht65537](2025/WHY2025%20CTF/README.md) | Crypto — RSA (common n, different e) | — | EGCD |
| 2024 | UrmiaCTF 2024 | [Rasa](2024/UrmiaCTF%202024/README.md) | Crypto — RSA common modulus | two ciphers, different e | EGCD |
| 2024 | H7CTF 2024 | [OG Fermat](2024/H7CTF%202024/README.md) | Crypto — weak RSA (Fermat) | factor n | decrypt |
| 2025 | RITSEC CTF 2025 | [StarShip Registration](2025/RITSEC%20CTF%202025/README.md) | Go — indirect call | win addr + offset | indirect call |
| 2025 | WatCTF F25 | [hex-editor-xtended-v2](2025/WatCTF%20F25/README.md) | Misc — /proc/self/mem write | overwrite blacklist | read secret |
| 2025 | smileyCTF 2025 | [debuggable3](2025/smileyCTF%202025/README.md) | Misc — GDB DWARF | DW_AT_comp_dir/name | arbitrary file read ($_shell) |
| 2025 | Infobahn CTF 2025 | [pwn a brainrot](2025/Infobahn%20CTF%202025/README.md) | Rust — OOB | arbitrary read/write | ret2execve |
| 2026 | 0xFUN CTF 2026 | [chaos](2026/0xFUN%20CTF%202026/README.md) | VM — OOB dispatch | dispatch table overwrite | indirect call -> system |
| 2025 | Dreamhack CTF Season 7 Round #2 (Div. 2) | [Simple Note Manager](2025/Dreamhack%20CTF%20Season%207%20Round%20%232%20%28Div.%202%29/README.md) | Web — command injection | cookie injection | RCE |
| 2024 | USCCTF 2024 | [Tommy's adventure](2024/USCCTF%202024/README.md) | Web — JWT + logic | forge cookie | auth bypass |
| 2024 | PatriotCTF 2024 | [Impersonate](2024/PatriotCTF%202024/README.md) | Web — JWT forgery | forge token | auth bypass |
| 2024 | USCCTF 2024 | [Tictocket](2024/USCCTF%202024/README.md) | Web — logic error | board overwrite | win game |
| 2025 | TJCTF 2025 | [double nested](2025/TJCTF%202025/README.md) | Web — XSS/CSP/SOP bypass | iframe data base64 | exfil via webhook |

[Back to top](#ctf-pwn-archive)

---

Challenge names link to the source CTF `README.md` (per-event writeup tables). Individual `exploit.*` / writeup files live inside each challenge directory.
