# Guida allo studio — Scratch-OS Program Loader (versione big), Gruppo 13

Questa guida spiega tutto il progetto partendo da zero. È divisa così:

1. Come provare i test
2. Sintesi generale (da leggere per prima)
3. Concetti di base che servono per capire il resto
4. Mappa della memoria
5. Struttura dei file e dipendenze (chi include chi, e perché)
6. Ordine di build: cosa viene compilato, come e perché
7. Ordine di esecuzione: dal reset al prompt
8. Il percorso completo di `run print_plain`, passo per passo
9. File per file, funzione per funzione
10. W^X e MPU nel dettaglio, con i numeri
11. Cosa succede nei test, uno per uno
12. Domande possibili all'orale (con risposta breve)

---

## 1. Come provare i test

### Perché in `group13` non c'è la cartella dei test

Il test kit è materiale del professore e sta già in
`course-material/project/test-kit/`. Non l'ho copiato, per non avere due copie
che possono divergere (per esempio se il prof pubblica un aggiornamento, come
gli annunci del 2026-11-11 e 2026-11-25). Il `Makefile` lo legge da lì con la
variabile:

```make
TEST_KIT ?= ../course-material/project/test-kit
```

Il percorso è relativo a `group13/`, quindi funziona finché `group13` e
`course-material` stanno nella stessa cartella `Project/`. Se spostate il repo
altrove, basta passare il percorso: `make test TEST_KIT=/percorso/test-kit`.

I **sorgenti** dei programmi di test, invece, sono copiati in `programs/`,
perché la consegna chiede che il repository contenga tutto il necessario per
ricostruire i programmi dentro `build/fs.img`.

### Come lanciarli (sempre dentro WSL)

`run_tests.py` usa `select()` sulle pipe di QEMU, che non funziona con il
Python di Windows: va eseguito in WSL (Ubuntu), dove ci sono anche
`arm-none-eabi-gcc` e `qemu-system-arm`.

```sh
wsl                       # da PowerShell: entra in Ubuntu
cd /mnt/c/Users/salvo/Desktop/UNI/Magistrale/Embedded/Project/group13
make clean                # opzionale: riparte da zero
make test                 # compila tutto, crea l'immagine di test, lancia i 14 test
```

Risultato atteso, alla fine:

```text
PASS nonzero_slot_relocation
...
PASS wx_exec_data
SUMMARY suite=big passed=14 failed=0 total=14
```

`make test` fa tre cose in fila:

1. compila il kernel (`build/scratch-os.axf`) e i 9 programmi
   (`build/programs/*.elf`);
2. `make test-image`: lancia `generate_fixtures.py` del test kit, che prende i
   nostri 9 ELF (con `print_plain` per primo), crea 6 ELF rotti (`bad_magic`,
   `bad_header`, `too_large`, `bad_reloc`, `bad_rel_type`, `truncated_elf`) e
   impacchetta tutti e 15 in `build/test-kit/big/fs.img`;
3. lancia `run_tests.py --suite big` con quel kernel e quell'immagine.

Un solo test:

```sh
python3 ../course-material/project/test-kit/run_tests.py --suite big \
  --kernel build/scratch-os.axf --image build/test-kit/big/fs.img --test wx_exec_data
```

Provare a mano, con la shell interattiva:

```sh
make image && make run     # immagine "nostra" (9 programmi). Esci con Ctrl-C
```

Oppure con l'immagine di test (contiene anche i file rotti):

```sh
make test-image
qemu-system-arm -machine mps2-an385 -monitor null -nographic -serial stdio \
  -kernel build/scratch-os.axf \
  -device loader,file=build/test-kit/big/fs.img,addr=0x00200000,force-raw=on
```

e poi scrivete `ls`, `run bad_rel_type`, `run kernel_store`, ecc.

---

## 2. Sintesi generale

Scratch-OS è il piccolo sistema operativo costruito nei laboratori (Cortex-M3
simulato da QEMU, board `mps2-an385`). Prima del progetto ogni task veniva
compilato **insieme** al kernel: per aggiungere un programma bisognava
ricompilare tutto.

Il progetto aggiunge la capacità di **caricare programmi a run-time**, come fa
un sistema operativo vero:

- **Sul PC (build time)** ogni programma C viene compilato e linkato **da solo**
  in un file ELF, come se dovesse girare all'indirizzo 0. Lo script Python
  `tools/mkimage.py` mette tutti gli ELF, così come sono, in un unico file
  immagine `build/fs.img` (formato IMG1: un header, una directory di nomi, i
  file). QEMU carica questo file in FLASH all'indirizzo `0x00200000`: fa la
  parte di un "disco" in sola lettura.
- **Sulla board (run time)** c'è una **shell**, un task non privilegiato che
  legge comandi dalla UART: `help`, `ls`, `run <nome>`. La shell non può fare
  nulla da sola: chiede tutto al kernel con le **system call** (SVC) 11, 12, 13,
  14.
- Per `run <nome>` il **loader nel kernel**: trova il file nell'immagine,
  sceglie il primo dei 4 slot RAM liberi (4 KiB ciascuno), **controlla tutto
  l'ELF** prima di scrivere anche solo un byte, poi copia codice e dati nello
  slot, azzera il BSS, **riloca** (aggiunge l'indirizzo dello slot a ogni
  parola che contiene un indirizzo assoluto) e crea il task usando il codice
  dato dal prof (`task_program_create`).
- Il programma gira **non privilegiato**, e l'**MPU** gli permette di toccare
  solo il proprio slot. In più, nella versione big, vale **W^X**: il codice è
  leggibile ed eseguibile ma non scrivibile; dati e stack sono leggibili e
  scrivibili ma non eseguibili.
- Quando il programma finisce (ritorno da `main`, `sys_exit`, oppure un fault
  recuperabile) il codice dato dal prof stampa il messaggio, libera lo slot,
  sveglia la shell, e la shell ristampa il prompt.

Le due cose "extra" della versione big sono:

- **B1**: il kernel legge direttamente l'ELF (nella versione small un tool sul
  PC lo convertiva in un formato semplice, SFT1);
- **B2**: W^X con l'MPU.

---

## 3. Concetti di base

### Privilegiato / non privilegiato, Handler / Thread mode

Il Cortex-M3 ha due livelli: **privilegiato** (può toccare tutto, anche i
registri di sistema come l'MPU) e **non privilegiato** (limitato dall'MPU). Le
eccezioni (interrupt, SVC, fault) girano sempre in **Handler mode**, che è
privilegiato. I task girano in **Thread mode** con il bit `nPRIV` di `CONTROL`
a 1, quindi non privilegiati.

### Due stack: MSP e PSP

Il kernel usa il **Main Stack Pointer (MSP)**, i task il **Process Stack
Pointer (PSP)**. Ogni task ha il suo stack nella sua partizione.

### System call (SVC)

Un task non privilegiato chiede un servizio al kernel con l'istruzione
`svc #n`. L'hardware salva 8 registri (r0–r3, r12, lr, pc, xPSR: lo "stack
frame") sullo stack del task ed entra in `SVC_Handler`. Il kernel legge il
numero `n` dall'istruzione stessa (il byte a `pc - 2`), legge gli argomenti da
`frame[0..2]` (r0, r1, r2 salvati) e scrive il risultato in `frame[0]`: al
ritorno dall'eccezione l'hardware ricarica r0, e il task trova il risultato.

### PendSV e context switch

Il cambio di task avviene in `PendSV`, un'eccezione con la priorità più bassa
(0xE0). Chi vuole un cambio (SysTick a fine quanto, `task_yield`,
`task_delay`, fine di un programma) la rende solo "pendente"; parte appena non
c'è niente di più urgente in corso.

### Priorità (più basso = più urgente)

| Eccezione | Priorità |
|---|---|
| MemManage, BusFault, UsageFault | 0x00 (le più urgenti) |
| SVCall | 0x80 |
| UART TX interrupt | 0xC0 |
| PendSV, SysTick | 0xE0 |

Conseguenza importante: **durante una SVC l'interrupt della UART non può
partire** (0xC0 è meno urgente di 0x80). Ne parliamo nella sezione su
`uart_flush`.

### MPU

La Memory Protection Unit ha 8 regioni. Ognuna ha una base, una dimensione
(potenza di due, base allineata alla dimensione), permessi (AP: chi può
leggere/scrivere), il bit XN (execute never) e 8 **sottoregioni** che si
possono disabilitare una per una (campo SRD). Se due regioni si sovrappongono
**vince quella con il numero più alto**. Con `PRIVDEFENA` il codice
privilegiato (il kernel) vede comunque tutta la memoria, anche dove non ci sono
regioni; il codice non privilegiato invece riceve un **MemManage fault** su
ogni indirizzo non coperto da una regione che lo permetta.

### ELF

Il formato prodotto dal linker GCC. Le parti che usiamo:

- **ELF header** (52 byte all'inizio): magic `7f 45 4c 46`, classe (32 bit),
  endianness, tipo (`ET_EXEC`), macchina (`EM_ARM` = 40), entry point, dove
  stanno le due tabelle.
- **Program headers** (32 byte ciascuno): i **segmenti**. Un `PT_LOAD` dice
  "copia `p_filesz` byte del file dall'offset `p_offset` all'indirizzo
  `p_vaddr`, e la zona in memoria è grande `p_memsz`" (la differenza
  `p_memsz - p_filesz` è BSS, da azzerare). `p_flags` dice R/W/X.
- **Section headers** (40 byte ciascuno): le **sezioni** (`.text`, `.data`,
  `.bss`, `.rel.text`, `.symtab`, debug...). Una sezione è **allocata**
  (`SHF_ALLOC`) se occupa memoria quando il programma gira.
- **Sezioni REL** (`SHT_REL`): elenco di rilocazioni per un'altra sezione
  (`sh_info` dice quale), con la tabella dei simboli in `sh_link`. Ogni record
  ha 8 byte: `r_offset` (dove) e `r_info` (tipo nei bit 7:0, indice del simbolo
  nei bit 31:8).

### Rilocazione

Il programma è linkato come se partisse da 0. Se viene copiato a `0x20003000`,
ogni parola che contiene un **indirizzo assoluto** (un puntatore a una
variabile, una stringa, una funzione) è sbagliata di `0x20003000`: il loader
gliela somma. Le istruzioni di salto relative (`bl`) invece funzionano a
qualsiasi indirizzo e non si toccano. Con `--emit-relocs` il linker lascia
nell'ELF l'elenco dei punti da sistemare.

Tre tipi accettati:

- `R_ARM_ABS32` (2): parola a 32 bit con indirizzo assoluto → si somma la base;
- `R_ARM_THM_CALL` (10): `bl` Thumb, relativo al PC → si controlla e basta;
- `R_ARM_THM_JUMP24` (30): `b.w` Thumb, relativo → si controlla e basta.

Qualunque altro tipo in una sezione caricata → rifiuto con
`loader: unsupported relocation type N`.

### Thumb e bit 0

Il Cortex-M esegue solo Thumb. Un indirizzo di funzione ha il bit 0 a 1 (vuol
dire "Thumb"). Sommare la base (multiplo di 4096) non tocca il bit 0, quindi
si conserva da solo.

---

## 4. Mappa della memoria

| Indirizzi | Cosa |
|---|---|
| `0x00000000` … | FLASH: vettori, codice e costanti del kernel e della shell |
| `0x00200000` … `0x003fffff` | FLASH: `fs.img` (max 2 MiB), messo lì da QEMU |
| `0x20000000` – `0x20000fff` | partizione shell: stack 1 KiB + variabili di `shell.o` |
| `0x20001000` – `0x20001fff` | partizione idle |
| `0x20002000` – `0x20002fff` | slot 0 |
| `0x20003000` – `0x20003fff` | slot 1 |
| `0x20004000` – `0x20004fff` | slot 2 |
| `0x20005000` – `0x20005fff` | slot 3 |
| dopo | `.data`/`.bss` del kernel; in cima alla RAM lo stack del kernel (MSP) |

Dentro uno slot (esempio `print_plain`):

```text
base + 0x000  +---------------------------+  subregion 0  \
              | .text + .rodata (codice)  |  subregion 1   } codice: R+X (regione 2)
base + 0x484  | (fine codice)             |  subregion 2  /
base + 0x600  +---------------------------+  <- ALIGN(512)
              | .data, .bss               |  subregion 3..5: R+W, XN (regione 1)
              | (zeri fino a base+3072)   |
base + 0xC00  +---------------------------+  <- limite programma: 3072 byte
              | stack (1 KiB, cresce giù) |  subregion 6..7: R+W, XN
base + 0x1000 +---------------------------+  <- stack_top iniziale
```

---

## 5. Struttura dei file e dipendenze

### Elenco dei file

Legenda: **[base]** = dal prof, invariato; **[base+]** = dal prof, con una
piccola modifica nostra; **[nostro]** = scritto da noi.

```text
Makefile                [base+]  regole per programmi, immagine, test
boot/startup.s          [base]   vettori, Reset_Handler
include/cmsdk.h         [base]   registri hardware (UART, SCB, MPU...)
drivers/uart.c/.h       [base+]  UART; + uart_flush()
drivers/systick.c/.h    [base]   tick da 10 ms
kernel/irq.s/.h         [base]   irq_save / irq_restore (PRIMASK)
kernel/kprintf.c/.h     [base+]  printf del kernel, in polling; + chiama uart_flush()
kernel/svc_entry.s      [base]   SVC_Handler
kernel/syscall.c/.h     [base+]  tabella delle system call; + voci 11, 12, 13
kernel/pendsv.s         [base]   PendSV_Handler (context switch)
kernel/task.c/.h        [base+]  TCB, scheduler, ciclo di vita dei programmi; + campo e regione 2
kernel/mpu.c/.h         [base+]  regioni 0 e 1; + mpu_set_code_region (regione 2)
kernel/fault_entry.s    [base]   handler dei fault
kernel/faults.c         [base]   fault_dispatch: recuperabile o no
kernel/trace.c/.h       [base]   trace dello scheduler (non usato dal progetto)
kernel/image.c/.h       [nostro] lettura e validazione di IMG1
kernel/loader.c/.h      [nostro] validazione ELF, caricamento, rilocazione, SVC 11-13
kernel/project.c        [nostro] task_project_configure(): configura la shell
src/main.c              [base]   main del kernel
src/idle.c              [base]   task idle
src/tasks.h             [base+]  + dichiarazione di shell_main
src/shell.c             [nostro] la shell
lib/syscalls.s/.h       [base]   stub svc #n (usati da shell e programmi)
lib/printf.c/.h         [base]   printf dei task (via sys_write)
lib/format.c/.h         [base]   formattazione (%d %u %x %s %c)
scripts/mps2_m3.ld      [base]   linker script del kernel
programs/crt0.s         [nostro] startup dei programmi
programs/program.ld     [nostro] linker script dei programmi
programs/*.c            [test kit] i 9 programmi di test
tools/mkimage.py        [nostro] tool host
build/fs.img, build/scratch-os.axf  consegnati (richiesto dall'assignment)
```

### Chi include / chiama chi (lato kernel)

```text
syscall.c ──include──> loader.h          (per mettere 11,12,13 nella tabella)
loader.c  ──include──> image.h           (trovare il file nell'immagine)
          ──include──> task.h            (slot liberi, task_program_create, tcb_current, tasks[])
          ──include──> kprintf.h         (messaggio "unsupported relocation type")
image.c   ──usa──────> __fs_image_start  (simbolo del linker script = 0x00200000)
task.c    ──include──> mpu.h             (regione 1 e ora anche regione 2 a ogni switch)
project.c ──include──> task.h, tasks.h   (task_configure_shell, shell_main)
kprintf.c ──include──> uart.h            (uart_putc_polled, uart_flush)
```

Perché questa divisione:

- **`image.c` separato da `loader.c`**: l'immagine (directory di nomi) e il
  formato del singolo programma (ELF) sono due cose diverse. `ls` usa solo
  l'immagine; `run` usa entrambi.
- **`loader.c` contiene anche le SVC 11–13**: sono il "lato kernel" della
  shell per immagine e loader; tenerle accanto al codice che usano evita di
  esportare funzioni interne. `syscall.c` deve solo conoscere i tre nomi
  (`loader.h`).
- **`project.c` separato da `shell.c`**: il linker script mette nella
  partizione della shell le variabili di **`shell.o`**. `shell.c` deve
  contenere solo codice non privilegiato della shell. La configurazione del
  task (`task_project_configure`) è codice kernel e deve stare altrove.
- **`lib/` è compilata due volte**: una per il kernel/shell (in FLASH) e una per
  ogni programma (dentro l'ELF). Un programma non condivide **nessun** codice
  con il kernel (requisito R1): ha il suo `printf`, i suoi stub, il suo
  `crt0`.

### Chi chiama chi (lato utente)

```text
shell.c    ──> printf / write_all (lib/printf.c) ──> sys_write (lib/syscalls.s) ──svc #1──> kernel
           ──> sys_read, task_delay, sys_image_count, sys_image_name,
               sys_program_run, sys_program_wait (lib/syscalls.s) ──svc #n──> kernel
programma  ──> crt0.s _start ──> main ──> printf ... ──> sys_exit (svc #4)
```

---

## 6. Ordine di build

`make test` / `make image` fanno, in quest'ordine:

1. **Kernel** (`make` = target `all`): ogni `.c`/`.s` di `boot kernel drivers
   lib src` diventa `build/<cartella>/<nome>.o` (flag `-mthumb
   -mcpu=cortex-m3 -O0 -g3 -ffreestanding -nostartfiles`), poi link con
   `scripts/mps2_m3.ld` → `build/scratch-os.axf` + `build/output.map`.
   `src/shell.c` diventa `build/src/shell.o`, e il linker script mette le sue
   `.data/.bss` nella partizione shell (regola `*shell.o(...)`).
2. **Oggetti di libreria dei programmi**, in una cartella separata
   `build/programs/lib/`: `crt0.o`, `printf.o`, `format.o`, `syscalls.o`, con i
   flag dei programmi (in più `-fno-unwind-tables
   -fno-asynchronous-unwind-tables`).
3. **Ogni programma**: `arm-none-eabi-gcc ... -T programs/program.ld
   -nostdlib -nostartfiles -Wl,--emit-relocs -Wl,-z,max-page-size=4
   <lib objs> programs/X.c -lgcc -o build/programs/NOME.elf`.
   - `--emit-relocs`: tiene le rilocazioni nell'eseguibile finale;
   - `-z max-page-size=4`: senza, il linker allinea i segmenti nel file a
     pagine da 64 KiB e l'ELF diventa enorme;
   - `-lgcc`: helper del compilatore, se servono;
   - niente `-fPIC`: il codice è normale, la rilocazione la fa il loader.
   - La regola usa `.SECONDEXPANSION` per mappare il nome nell'immagine al
     sorgente (`global_state` ← `globals_bss_const.c`, `thumb_ptr` ←
     `thumb_function_pointer.c`, `nonzero_slot` ← `nonzero_slot_relocation.c`).
4. **Immagine**: `python3 tools/mkimage.py image build/fs.img NOME=build/programs/NOME.elf ...`
   (variabile `PROGRAMS`).
5. **Immagine di test** (`make test-image`) e **test** (`make test`).

Verificare un ELF: `arm-none-eabi-readelf -h -l -S -r build/programs/print_plain.elf`.
Si vede: `Type: EXEC`, `Entry point address: 0x1` (`_start` a 0, bit Thumb),
due `LOAD` (`R E` a 0 e `RW` a `0x600`), e solo rilocazioni `R_ARM_ABS32`,
`R_ARM_THM_CALL`, `R_ARM_THM_JUMP24` in `.rel.text`.

---

## 7. Ordine di esecuzione: dal reset al prompt

1. **Reset**: il processore legge dalla tabella dei vettori (indirizzo 0) lo
   stack iniziale (`_estack`) e l'indirizzo di `Reset_Handler`.
2. **`Reset_Handler`** (`boot/startup.s`): disabilita gli interrupt, copia
   `.data` dalla FLASH alla RAM, azzera `.bss`, imposta `VTOR`, abilita i
   handler separati per MemManage/BusFault/UsageFault (`SHCSR`), abilita il
   trap della divisione per zero, imposta le priorità, riabilita gli
   interrupt, chiama `main`.
3. **`main`** (`src/main.c`): `uart_init()`, stampa
   `scratch-os: kernel started`, `systick_init()` (tick da 10 ms),
   `mpu_init()` (regione 0 = FLASH, MPU accesa con `PRIVDEFENA`), poi `svc #5`.
4. **SVC 5 → `task_start_first()`** (`kernel/task.c`):
   - chiama `task_project_configure()` → **nostro** `project.c` →
     `task_configure_shell(...)` riempie il TCB 0 (la shell) con entry
     `shell_main`, stack, partizione;
   - prepara shell e idle (copia dati, costruisce lo stack frame iniziale);
   - stampa `scheduler: round robin, quantum 5 ticks`;
   - programma la regione MPU 1 (partizione della shell) e la regione 2
     (spenta, perché la shell ha `code_subregions = 0`);
   - imposta PSP e `nPRIV`, e ritorna dall'eccezione con `0xFFFFFFFD`: il
     processore "torna" in Thread mode, su PSP, non privilegiato, a
     `shell_main`.
5. **`shell_main`** stampa `scratch> ` e aspetta caratteri. Quando non ce ne
   sono fa `task_delay(1)`: la shell si blocca per un tick e gira l'idle (che
   fa `wfi`). Ogni 10 ms SysTick la sveglia e ricontrolla.

---

## 8. Il percorso di `run print_plain`, passo per passo

1. QEMU riceve `run print_plain\n` sulla UART. La shell legge un carattere
   alla volta con `sys_read()` (SVC 2), lo memorizza nella riga e lo
   ristampa (echo) con `write_all` → `sys_write` (SVC 1) → buffer di
   trasmissione della UART.
2. Arriva `\n`: la shell stampa `\n`, la riga è `run print_plain`. Le prime
   4 lettere sono `run `, quindi `cmd_run("print_plain")`.
3. `sys_program_run(name)` → `svc #13` → `SVC_Handler` → `svc_dispatch` →
   `table[13]` = **`sys_program_run_impl`** (`loader.c`), nel contesto del
   kernel (privilegiato, MSP), con `tcb_current` = la shell.
4. **Lettura del nome**: byte per byte; ogni byte deve essere nella partizione
   della shell o in FLASH; NUL entro 16 byte; nome non vuoto. Altrimenti `-1`.
   Il nome viene copiato in un buffer locale del kernel (16 byte).
5. **`image_find`** (`image.c`): valida l'intera immagine (se non valida `-1`)
   e cerca il nome nella directory (se non c'è `-2`). Restituisce puntatore al
   file in FLASH e dimensione.
6. **Slot libero**: il primo tra 0,1,2,3 con `task_program_slot_free()`. Se
   nessuno `-3`. Base = `0x20002000 + slot * 4096`.
7. **Validazione completa** (nessuna scrittura): `elf_check` (header,
   segmenti, entry) e `elf_relocate(..., apply=0)` (sezioni REL, simboli,
   tipi, posizioni, overflow). Se qualcosa non va `-4` (e per un tipo di
   rilocazione sconosciuto stampa prima `loader: unsupported relocation type N`).
8. **Caricamento**: `elf_load` azzera `[base, base+3072)` e copia la parte
   "file" di ogni `PT_LOAD`; poi `elf_relocate(..., apply=1)` somma `base` a
   ogni parola `R_ARM_ABS32`.
9. **`task_program_create(slot, name, base+entry, base+4096, 0)`** (codice del
   prof): genera l'id (`generazione << 2 | slot` → 4 per il primo programma in
   slot 0), costruisce lo stack frame iniziale (pc = entry), mette il task in
   READY e stampa `loader: print_plain slot=0 base=0x20002000 id=4`. Prima di
   stampare, `kprintf` chiama `uart_flush()`, così l'echo `run print_plain\n`
   della shell esce prima.
10. Il loader scrive `code_subregions = 3` nel TCB dello slot (codice fino a
    `0x484` → 3 sottoregioni da 512). Siamo ancora dentro la SVC: PendSV non
    può partire prima, quindi il task non gira con un valore sbagliato.
11. La SVC ritorna `4` alla shell. La shell chiama `sys_program_wait(4)` (SVC
    14, codice del prof): la shell passa in WAITING e chiede un cambio di task.
12. **PendSV** → `task_switch_context()` sceglie il programma (READY),
    programma la regione 1 (slot, RW, XN) e la regione 2 (codice, RO+X per il
    task, SRD = `0xF8`). Ritorno dall'eccezione: il programma parte a `_start`.
13. `_start` (crt0) → `main` → `printf("print_plain: hello ...")` → `sys_write`
    nel buffer UART.
14. `main` ritorna → `_start` chiama `sys_exit` (SVC 4) → `task_finish_current()`
    (prof): stampa `program print_plain exited` (dopo il flush), salva lo
    stato 0 per l'id 4, mette lo slot in UNUSED (libero subito), scrive 0 nel
    r0 salvato della shell, la rimette READY, chiede un cambio.
15. La shell riprende dopo `sys_program_wait`, torna in cima al ciclo e stampa
    `scratch> `.

---

## 9. File per file, funzione per funzione

### `programs/crt0.s` — startup del programma

- **`_start`**: è in `.text.start`, così il linker script lo mette per primo
  (indirizzo 0 → entry `0x1`). Fa `bl main`, poi `bl sys_exit`. Non deve
  preparare nulla: il loader ha già copiato i dati e azzerato il BSS, e lo
  stack pointer lo imposta il kernel (`base + 4096`). Serve perché "ritornare
  da `main` deve equivalere a `sys_exit()`" (R1). Usa `sys_exit` del programma
  stesso (in `lib/syscalls.s` ricompilato), non codice del kernel.

### `programs/program.ld` — linker script dei programmi

- `ENTRY(_start)`, origine 0.
- `PHDRS` espliciti: `text` con `FLAGS(5)` = R+X, `data` con `FLAGS(6)` = R+W.
  Così sappiamo esattamente quali segmenti ci sono e con che permessi.
- `.text`: `_start`, codice, `.rodata` (costanti e stringhe) → segmento text.
- `. = ALIGN(512)`: i dati partono al confine di sottoregione successivo, così
  codice e dati non stanno mai nella stessa sottoregione MPU da 512 byte (W^X).
- `.data` e `.bss` → segmento data. `.bss` è `NOLOAD`: nel file non occupa
  byte (diventa `p_memsz > p_filesz`).
- `/DISCARD/`: butta `.ARM.exidx/.ARM.extab` (tabelle di unwind con
  rilocazioni `R_ARM_PREL31`, non accettate) e `.comment`.
- Effetto collaterale utile: anche se un programma non ha dati, il segmento
  `data` esiste (vuoto). Il generatore del test `too_large` ha bisogno di un
  `PT_LOAD` scrivibile in `print_plain`, che non ha variabili globali.

### `tools/mkimage.py` — tool host

- **`main()`**: crea il parser `argparse` con il sottocomando `image OUTPUT
  NAME=ELF...`.
- **`cmd_image()`**: per ogni argomento controlla `NAME=PATH`, nome valido
  (regex `[A-Za-z0-9_-]{1,15}`), nome non duplicato, file leggibile; chiama
  `check_elf`; poi `pack`; controlla la dimensione ≤ 2 MiB; solo alla fine
  scrive il file e stampa `IMG1: OUTPUT (N bytes, C programs)`. Ogni errore
  passa da `parser.error()` → `mkimage.py: error: <motivo>` su stderr ed exit
  2, **prima** di scrivere l'output.
- **`check_elf()`**: almeno 40 byte, magic ELF, 32 bit little endian, `ET_EXEC`
  e `EM_ARM`. Il controllo completo lo fa il kernel (B1: il tool "impacchetta
  e basta").
- **`pack()`**: header 20 byte (magic `0x31474d49`, versione 1, dimensione,
  numero, directory a 20), directory (nome 16 byte con zeri, offset, size),
  poi i file in ordine, ognuno allineato a 4 con zeri. `image_size` = fine
  dell'ultimo file.

### `kernel/image.c` — immagine IMG1

- **`header()`, `entry(i)`**: puntatori alla struttura in FLASH
  (`__fs_image_start` = `0x00200000`, dal linker script). Le strutture sono
  allineate a 4 (directory_offset multiplo di 4, entry da 24 byte), quindi si
  leggono come `uint32_t` normali.
- **`name_length()`**: nome valido = 1–15 caratteri ammessi seguiti da NUL
  entro 16 byte; restituisce 0 se non valido.
- **`name_equal()`**: confronto fino al NUL (max 16 byte).
- **`image_count()`**: **valida tutta l'immagine** e restituisce il numero di
  programmi o -1. Controlli: magic, versione, `image_size` in [20, 2 MiB],
  `count` in [1, 32], `directory_offset` ≥ 20 e multiplo di 4, directory dentro
  l'immagine, per ogni entry nome valido, offset multiplo di 4, size ≥ 40, file
  dopo la directory (`contents_start` = fine directory arrotondata a 4) e
  dentro l'immagine; per ogni coppia di entry nessun nome duplicato e nessuna
  sovrapposizione. Ogni calcolo è scritto in forma anti-overflow
  (`size <= image_size - offset` invece di `offset + size <= image_size`).
  Perché rivalidare ogni volta: l'immagine è in sola lettura e piccola (≤ 32
  entry), quindi è economico e non serve stato.
- **`image_name(i)`**: valida e restituisce il nome dell'entry i (o 0).
- **`image_find(name, &file, &size)`**: valida, cerca per nome; 0 trovato, -1
  immagine non valida, -2 non trovato. **Nessuna copia**: restituisce un
  puntatore dentro la FLASH (R3).

### `kernel/loader.c` — il cuore del progetto

Helper:

- **`rd16`, `rd32`**: leggono un valore little-endian **byte per byte**. Perché:
  in un ELF rotto le tabelle possono stare a offset non allineati; una lettura
  a 32 bit non allineata potrebbe dare fault, e **un fault nel kernel è
  irrecuperabile**.
- **`fits(off, len, size)`**: `[off, off+len)` sta in `[0, size)`? Scritto come
  `off <= size && len <= size - off` per non andare mai in overflow.
- **`in_range(p, len, start, end)`**: stessa cosa per intervalli di memoria
  (copia di quella in `syscall.c`).
- **`ph(f, in, i, field)`, `sh(...)`**: leggono il campo di un program/section
  header (solo dopo aver controllato che la tabella intera stia nel file).

**`elf_check(file, size, &info)`** — controlla header e segmenti:

1. almeno 52 byte; `e_ident`: magic, classe 1 (32 bit), dati 1 (LE),
   versione 1;
2. `e_type = ET_EXEC`, `e_machine = EM_ARM`, `e_version = 1`, dimensioni dei
   record 52/32/40;
3. tabella dei program header (1–16 entry) e dei section header dentro il file;
4. **passo 1 sui segmenti**: rifiuta `PT_DYNAMIC`/`PT_INTERP`; per ogni
   `PT_LOAD`: `filesz ≤ memsz`, parte file dentro il file, `[vaddr,
   vaddr+memsz)` dentro `[0, 3072)` (questo garantisce programma ≤ 3072 byte e
   stack da 1 KiB libero), mai W e X insieme; calcola `code_end` (fine
   massima dei segmenti eseguibili);
5. `code_subregions = ceil(code_end / 512)`, `code_limit = code_subregions * 512`;
6. **passo 2**: nessuna sovrapposizione tra segmenti; ogni segmento scrivibile
   inizia sopra `code_limit` (altrimenti sarebbe dentro una sottoregione
   eseguibile → violerebbe W^X);
7. **entry**: bit 0 a 1 (Thumb), `entry & ~1` dentro la parte file di un
   segmento eseguibile.

**`site_in_file(f, in, site, len)`**: dato un indirizzo del programma,
trova il `PT_LOAD` che lo contiene nella parte file e restituisce l'offset nel
file (serve per leggere il valore originale della parola da rilocare).

**`elf_relocate(file, size, info, base, apply)`** — due modalità:
`apply = 0` solo controlli, `apply = 1` applica (solo dopo che il controllo è
passato e i segmenti sono stati copiati). Per ogni sezione:

- rifiuta `SHT_RELA`, `SHT_DYNAMIC`, `SHT_DYNSYM` (fuori dal sottoinsieme ELF
  ammesso);
- per ogni `SHT_REL`: entry size 8, dimensione multipla di 8, tabella nel
  file; `sh_link` valido e di tipo `SHT_SYMTAB` con entry 16 nel file;
  `sh_info` valido;
- se la sezione destinazione **non** è allocata (es. `.debug_info`) i record
  vengono ignorati (devono solo stare nel file, già verificato);
- se è allocata, non deve essere `SHT_NOBITS` (niente rilocazioni nel BSS:
  non ci sono byte nel file da cui leggere la parola);
- per ogni record:
  - simbolo: indice < numero di simboli, e `st_shndx != 0` (definito);
  - tipo: ABS32 (allineamento 4), THM_CALL / THM_JUMP24 (allineamento 2),
    altro → stampa `loader: unsupported relocation type N` e rifiuta;
  - `r_offset` (in un `ET_EXEC` è un **indirizzo virtuale**, non un offset
    nella sezione) allineato, con 4 byte dentro la sezione destinazione e dentro
    la parte file di un `PT_LOAD`;
  - per ABS32: `word + base` non deve andare in overflow; in modalità apply
    `*(base + site) += base`.

**`elf_load(file, info, base)`**: azzera `[base, base+3072)` (BSS, padding,
resti del programma precedente) e copia byte per byte la parte file di ogni
`PT_LOAD` a `base + p_vaddr`.

System call:

- **`sys_image_count_impl`** (SVC 11): `image_count()`.
- **`sys_image_name_impl(index, buf, cap)`** (SVC 12): -1 se immagine/indice
  non validi, `cap` fuori da 1..16, o `[buf, buf+cap)` non nella partizione
  del chiamante (la FLASH non è accettata: è una destinazione da scrivere).
  Copia al massimo `cap-1` caratteri + NUL; se il nome non ci stava restituisce
  -1 (ma il prefisso è stato copiato, come chiede la specifica).
- **`sys_program_run_impl(name)`** (SVC 13): i passi della sezione 8. Ordine
  dei controlli: puntatore/stringa → immagine → ricerca → slot libero →
  validazione ELF → caricamento → creazione. I valori restituiti sono quelli
  della specifica (-1, -2, -3, -4 o l'id).

### `kernel/project.c`

- **`task_project_configure()`**: definizione "forte" della funzione che nel
  base è `weak` (vuota). `task_start_first()` la chiama; noi configuriamo la
  shell con i simboli del linker (`_shell_stack_top`, `_shell_part_start`,
  ...). Il linker preferisce la definizione forte a quella weak.

### `src/shell.c`

- **`read_line(line)`**: legge con `sys_read()` (non bloccante: -1 se non c'è
  nulla → `task_delay(1)` per non sprecare CPU); CR o LF chiudono la riga
  stampando un `\n`; memorizza ed echoa al massimo 31 caratteri, gli altri li
  scarta senza echo; nessun editing, nessun trim.
- **`equal(a, b)`**: confronto di stringhe (niente libreria C).
- **`cmd_ls()`**: `sys_image_count()`; se negativo `error: no valid image`,
  altrimenti per ogni indice `sys_image_name(i, buf, 16)` e stampa. Il buffer
  è sullo stack della shell, quindi nella sua partizione (altrimenti la SVC
  rifiuterebbe).
- **`cmd_run(name)`**: `sys_program_run`; se ok `sys_program_wait` (lo stato si
  ignora: il kernel ha già stampato come è finito); altrimenti -2 →
  `program not found`, -3 → `no free slot`, altro → `cannot be loaded`.
- **`shell_main()`**: ciclo: prompt, riga, comando. Solo `help` e `ls` esatti, e
  `run ` seguito da almeno un carattere (il nome è tutto il resto, anche un
  secondo spazio). Tutto il resto → `error: unknown command`.

### Modifiche ai file del base

- **`kernel/task.h`**: nuovo campo `uint8_t code_subregions` nella `struct
  tcb` (dopo `executable`; `sp` resta il primo campo perché PendSV in assembly
  lo legge all'offset 0). 0 = nessuna regione codice (shell, idle).
- **`kernel/task.c`**: in `task_start_first()` e in `task_switch_context()`,
  dopo `mpu_set_task_region(...)`, chiamata a
  `mpu_set_code_region(part_start, code_subregions)`. Così a **ogni** cambio
  di task la regione 2 viene riprogrammata per il nuovo programma o spenta.
- **`kernel/mpu.c/.h`**: `mpu_set_code_region(base, n)`: se `n == 0` spegne la
  regione 2 (`RASR = 0`); altrimenti regione 2 = 4 KiB a `base`, AP = 010
  (privilegiato RW, non privilegiato sola lettura), eseguibile (XN = 0),
  S + C come la regione 1, `SRD = ~((1 << n) - 1)`.
- **`kernel/syscall.c`**: 3 voci in più nella tabella (11, 12, 13).
- **`drivers/uart.c/.h`**: `uart_flush()`: con interrupt mascherati
  (`irq_save`) svuota il buffer di trasmissione scrivendo i byte in polling.
- **`kernel/kprintf.c`**: chiama `uart_flush()` prima di stampare.
- **`src/tasks.h`**: dichiarazione di `shell_main`.
- **`Makefile`**: regole per programmi, immagine, test-image, test.

Perché serve `uart_flush`: i task scrivono nel buffer, che viene svuotato
dall'interrupt UART TX (priorità 0xC0). `kprintf` invece scrive direttamente
sulla UART in polling, e viene chiamato dentro le SVC (0x80) o i fault (0x00),
dove l'interrupt TX **non può** girare. Senza flush la riga del kernel (per
esempio `program X exited`) uscirebbe **prima** dei byte del programma ancora
nel buffer, e il transcript non coinciderebbe con quello atteso.

### Codice del prof usato senza modifiche (da conoscere comunque)

- **`svc_dispatch`** (`syscall.c`): legge il numero dalla `svc`, chiama la
  funzione della tabella, scrive il risultato in `frame[0]`. Numeri sconosciuti,
  0 e 5 da un task → -1.
- **`sys_write_impl`**: accetta il buffer solo se tutto nella partizione del
  chiamante o in FLASH.
- **`task_program_create`**: crea il task del programma (id con generazione,
  stack frame iniziale, READY, stampa la riga `loader:`).
- **`task_wait_program` / SVC 14**: il chiamante va in WAITING; quando il
  programma finisce il risultato viene scritto nel suo r0 salvato. -1 per id
  0, il proprio id, id sconosciuti o vecchi.
- **`complete_program` / `task_finish_current` / `task_fault_current`**: salvano
  lo stato (0 o -2), liberano subito lo slot (UNUSED), svegliano chi aspetta,
  chiedono un cambio di task.
- **`fault_dispatch`** (`faults.c`): se il fault viene da un task (EXC_RETURN
  con PSP), non è avvenuto durante lo stacking/unstacking ed è un programma
  caricato → stampa `<Kind> in loaded program: CFSR=0x... [address=0x...]`,
  pulisce CFSR e chiama `task_fault_current()`. Altrimenti stampa
  `unrecoverable` e si ferma.
- **`PendSV_Handler`** (`pendsv.s`): salva r4–r11 del task vecchio sul suo
  stack e il suo SP nel TCB, chiama `task_switch_context()`, ricarica r4–r11 e
  PSP del nuovo, ritorna con `0xFFFFFFFD`.

---

## 10. W^X e MPU con i numeri

Regioni attive mentre gira un programma (esempio `print_plain` in slot 0):

| Regione | Base | Dim. | Permessi per il programma | RASR |
|---|---|---|---|---|
| 0 | `0x00000000` | 4 MiB | lettura + esecuzione (AP=110 RO) | `0x0602002B` |
| 1 | `0x20002000` | 4 KiB | lettura/scrittura, **XN** (AP=011) | `0x13060017` |
| 2 | `0x20002000` | 4 KiB, SRD `0xF8` | sottoregioni 0–2: **sola lettura + esecuzione** (AP=010) | `0x0206F817` |

Calcolo per `print_plain`: il codice finisce a `0x484` = 1156 byte →
`n = ceil(1156/512) = 3` → sottoregioni 0, 1, 2 abilitate →
`SRD = ~0b00000111 = 0b11111000 = 0xF8`.

Come si combinano:

- indirizzo in `[base, base+0x600)`: regione 2 (numero più alto) → il
  programma può leggere ed eseguire, **non scrivere**;
- indirizzo in `[base+0x600, base+0x1000)`: la regione 2 ha quella
  sottoregione disabilitata → vale la regione 1 → leggere e scrivere sì,
  **eseguire no**;
- qualsiasi altro indirizzo RAM (kernel, shell, altri slot): nessuna regione
  → MemManage fault.

Perché la regione 2 è "privilegiato RW / non privilegiato RO" e non "RO per
tutti": il kernel (per esempio il loader che carica un **altro** programma
mentre questo è il task corrente, come nel test `nonzero_slot`) deve poter
scrivere. Con RO per tutti anche il kernel riceverebbe un fault.

Perché la regione 2 deve avere un numero più alto della 1: dove si
sovrappongono vince il numero più alto. Se fosse il contrario la regione 1
(RW+XN) coprirebbe tutto e il codice non sarebbe eseguibile.

Perché va spenta per shell e idle: altrimenti resterebbe attiva la regione
codice del programma precedente, e la shell potrebbe leggere/eseguire il codice
di uno slot che non è suo (rottura dell'isolamento).

Perché `executable = 0` in `task_program_create`: così la regione 1 dello slot
ha XN; senza la regione 2 il programma non potrebbe eseguire nulla. W^X nasce
dalla combinazione delle due.

I due test W^X:

- `wx_write_code`: scrive in `main` (sottoregione codice) → regione 2, scrittura
  non permessa → **DACCVIOL** (bit 1) + **MMARVALID** (bit 7) → `CFSR=0x82
  address=<indirizzo di main>`.
- `wx_exec_data`: salta in `data_code` (in `.data`, a `0x600`) → regione 1 con
  XN → **IACCVIOL** (bit 0) → `CFSR=0x1`, senza address (per i fetch MMFAR
  non è valido).

---

## 11. I test, uno per uno

| Test | Cosa succede nel nostro codice |
|---|---|
| `nonzero_slot_relocation` | `nonzero_slot` in slot 0 chiama `sys_program_run("thumb_ptr")`: il nome sta nel suo slot (partizione del chiamante). `thumb_ptr` va in slot 1 (base `0x20003000`, id 5): il puntatore a funzione in `.data` viene rilocato con la base dello slot 1. Il padre aspetta con SVC 14 e riceve 0. |
| `global_state` | `.data` copiata (37), `.bss` azzerato (0), tabella `const` in `.rodata` (16): verifica copia, zero e rilocazione dei puntatori alle stringhe. |
| `thumb_ptr` | puntatore a funzione con bit 0 = 1 dopo la rilocazione. |
| `normal_return` | `main` ritorna → `_start` chiama `sys_exit`. |
| `explicit_exit` | `sys_exit` dentro `main`. |
| `kernel_store` | scrittura a `0x20000000` (partizione shell) → nessuna regione → MemManage `CFSR=0x82 address=0x20000000`; poi `print_plain` riusa lo slot 0 con id 8 (generazione 2: `2<<2 | 0`). |
| `bad_magic` | primi 4 byte `BAD!` → `elf_check` rifiuta → -4. |
| `bad_header` | `EI_CLASS = 2` (64 bit) → rifiuto. |
| `too_large` | `p_memsz` del segmento scrivibile portato a `3073 - p_vaddr` → fine oltre 3072 → rifiuto. |
| `bad_reloc` | primo record della prima REL di una sezione allocata con `r_offset` = fine della sezione → sito fuori sezione → rifiuto (senza messaggio di tipo). |
| `unsupported_reloc` | lo stesso record con tipo 3 (`R_ARM_REL32`) → stampa `loader: unsupported relocation type 3` → rifiuto; poi `print_plain` ancora in slot 0 con id 4 (nessuno slot toccato). |
| `truncated_elf` | file tagliato dentro l'ultimo `PT_LOAD`, section table oltre la fine → rifiuto senza leggere fuori dal file, nessun fault. |
| `wx_write_code` | vedi sezione 10. |
| `wx_exec_data` | vedi sezione 10. |

---

## 12. Domande possibili all'orale

### Visione d'insieme

1. **Cosa fa il progetto in una frase?** Aggiunge a scratch-OS una shell e un
   loader che caricano programmi ELF compilati separatamente da un'immagine in
   FLASH in uno slot RAM, li rilocano e li eseguono isolati dall'MPU con W^X.
2. **Differenza tra versione small e big?** Nella small il tool converte l'ELF
   in SFT1 e il kernel legge solo SFT1, con una regione RWX per lo slot. Nella
   big il kernel legge e valida l'ELF (B1) e applica W^X (B2).
3. **Cosa è dato dal prof e cosa è vostro?** Dati: TCB, scheduler, id con
   generazione, `task_program_create`, SVC 14, uscita e fault recovery. Nostri:
   shell, SVC 11–13, lettura immagine, validazione/caricamento/rilocazione ELF,
   MPU per W^X, crt0 e linker script dei programmi, regole di build, mkimage.
4. **Perché i programmi non condividono codice col kernel?** Requisito R1: sono
   file indipendenti, come in un OS vero; e così un programma non dipende
   dagli indirizzi interni del kernel. Ognuno ha il suo printf, i suoi stub e
   il suo crt0.

### Build e ELF

5. **Perché si linka all'indirizzo 0?** Perché non si sa in quale slot verrà
   caricato; con base 0, ogni indirizzo assoluto è un offset nello slot e
   basta sommare la base.
6. **Cosa fa `--emit-relocs`?** Lascia le rilocazioni nell'ELF eseguibile
   finale, che il linker normalmente rimuove. Il loader le usa per sapere quali
   parole sistemare.
7. **Perché `-z max-page-size=4`?** Senza, il linker allinea i segmenti nel file
   a 64 KiB e l'ELF diventa enorme.
8. **Perché `-fno-unwind-tables` e il DISCARD di `.ARM.exidx`?** Le tabelle di
   unwind hanno rilocazioni `R_ARM_PREL31`, che il loader rifiuterebbe; non
   servono (niente eccezioni C++).
9. **Perché non `-fPIC`?** La consegna vuole codice normale rilocato dal loader;
   PIC userebbe una GOT e rilocazioni diverse.
10. **Perché `ALIGN(512)` prima dei dati?** Le sottoregioni MPU di uno slot da
    4 KiB sono di 512 byte: codice e dati devono stare in sottoregioni diverse
    per avere permessi diversi.
11. **Perché `_start` deve essere il primo?** Non è obbligatorio, ma lo mettiamo
    a 0 per avere un entry prevedibile (`0x1`); l'entry comunque viene letto
    da `e_entry`.
12. **Cosa c'è in un program header e in un section header?** PH: tipo, offset
    nel file, indirizzo, dimensione nel file e in memoria, flag R/W/X. SH: nome,
    tipo, flag (alloc, write, exec), indirizzo, offset, dimensione, link, info,
    entsize.
13. **Differenza tra segmento e sezione?** Le sezioni sono i pezzi fini usati dal
    linker; i segmenti dicono cosa caricare in memoria. Il loader copia i
    segmenti e usa le sezioni per trovare le rilocazioni.
14. **Perché `p_memsz` può essere più grande di `p_filesz`?** La differenza è BSS:
    va in memoria (a zero) ma non occupa byte nel file.

### Rilocazione

15. **Cos'è una rilocazione?** Un punto del programma che contiene un indirizzo
    assoluto e va corretto quando il programma viene spostato.
16. **Perché `THM_CALL` e `THM_JUMP24` non si modificano?** Sono salti relativi
    al PC: la distanza tra chiamante e chiamato non cambia spostando tutto il
    programma.
17. **Cosa significa `r_offset` in un ET_EXEC?** È un indirizzo virtuale del
    programma (con link a 0 = offset nello slot), non un offset nella sezione
    come negli oggetti `.o`.
18. **Perché basta sommare la base e non si ricalcola S + A?** Il linker ha già
    scritto nella parola il valore finale per indirizzo 0; spostando a `base`
    ogni indirizzo aumenta di `base`.
19. **Come si conserva il bit Thumb?** La base è multiplo di 4096: sommarla non
    cambia il bit 0.
20. **Perché controllate l'overflow di `word + base`?** Requisito di sicurezza:
    il valore originale può essere qualunque cosa in un file rotto; una somma
    che va oltre 32 bit darebbe un indirizzo senza senso.
21. **Perché rifiutate rilocazioni nel BSS?** Il BSS non ha byte nel file da cui
    leggere la parola, e viene azzerato.
22. **Perché le rilocazioni di sezioni non allocate si ignorano?** Riguardano il
    debug, che non viene caricato in memoria; devono solo stare nel file.
23. **Perché il simbolo deve essere definito?** Un simbolo non definito
    vorrebbe un linking dinamico, che non supportiamo.
24. **Come si vede l'elenco delle rilocazioni?** `arm-none-eabi-readelf -r
    build/programs/thumb_ptr.elf`.
25. **Cosa succede con un tipo non supportato?** Il kernel stampa
    `loader: unsupported relocation type N` (decimale), la SVC 13 restituisce
    -4 e la shell stampa `error: program cannot be loaded`.

### Validazione e robustezza (R9, B1)

26. **Perché validare tutto prima di copiare?** R9: un file rotto non deve
    cambiare nessuno slot. Per questo c'è un passo di sola verifica
    (`apply = 0`) e solo dopo il caricamento.
27. **Perché leggete i campi byte per byte?** In un file rotto le tabelle
    possono essere a indirizzi non allineati; un accesso non allineato o fuori
    range nel kernel sarebbe un fault irrecuperabile.
28. **Come evitate gli overflow nei controlli di range?** Scrivendo
    `off <= size && len <= size - off` invece di `off + len <= size`, che
    potrebbe "girare" oltre 2³².
29. **Perché limitate i program header a 16?** Il controllo di sovrapposizione è
    a coppie (O(n²)); `e_phnum` può arrivare a 65535 in un file rotto.
30. **Come gestite `truncated_elf`?** Il segmento e la section table vanno oltre
    la dimensione del file (`entry.size`): `fits()` fallisce e il file è
    rifiutato senza leggere oltre.
31. **Cosa controllate sull'entry point?** Bit 0 = 1 e `entry & ~1` dentro la
    parte file di un segmento eseguibile.
32. **Come garantite lo stack?** Ogni segmento deve finire entro 3072 byte;
    lo stack top è `base + 4096` (richiesto e verificato da
    `task_program_create`), quindi restano 1024 byte di stack.
33. **Cosa rifiutate nei segmenti?** `PT_DYNAMIC`, `PT_INTERP`, `filesz > memsz`,
    parte file fuori dal file, segmento fuori da `[0, 3072)`, W+X insieme,
    segmenti sovrapposti, segmenti scrivibili sotto il limite del codice.

### Immagine e tool

34. **Com'è fatto IMG1?** Header di 20 byte (magic `IMG1`, versione, dimensione,
    numero, offset directory), directory di entry da 24 byte (nome 16, offset,
    size), poi i file allineati a 4.
35. **Il kernel copia l'immagine in RAM?** No (R3): la legge in place in FLASH a
    `0x00200000` e copia solo i segmenti del programma nello slot.
36. **Quando validate l'immagine?** A ogni uso (count, name, find). È piccola e
    in sola lettura, quindi il risultato non cambia e non serve stato.
37. **Cosa fa la shell con un'immagine non valida?** `ls` → `error: no valid
    image`; `run` → `error: program cannot be loaded` (SVC 13 restituisce -1).
38. **Cosa rifiuta mkimage?** Zero o più di 32 file, nomi non validi o
    duplicati, file non leggibili, < 40 byte, non ELF ARM a 32 bit, immagine
    > 2 MiB. Tutto prima di scrivere, con `argparse` ed exit 2.

### System call

39. **Come passa gli argomenti una SVC?** In r0–r2; l'hardware li salva nello
    stack frame; il kernel li legge da `frame[0..2]` e scrive il risultato in
    `frame[0]`.
40. **Come fa il kernel a sapere il numero della SVC?** Lo legge dall'istruzione
    `svc #n` stessa, nel byte a `pc - 2`.
41. **Perché controllate che i buffer siano nella partizione del chiamante?**
    Il kernel è privilegiato e vede tutta la memoria: senza controllo un task
    potrebbe fargli leggere o scrivere memoria del kernel o di altri task.
42. **Perché per SVC 12 la FLASH non è ammessa ma per SVC 13 sì?** In SVC 12 il
    kernel **scrive** nel buffer (la FLASH non è scrivibile); in SVC 13 legge
    solo il nome, che può essere una stringa costante in FLASH (la shell).
43. **Perché il nome di SVC 13 si legge byte per byte?** Ogni byte va
    controllato: la stringa potrebbe uscire dalla partizione a metà.
44. **Valori di ritorno di SVC 13?** id ≥ 0; -1 nome/immagine; -2 non trovato;
    -3 nessuno slot; -4 file non valido.
45. **Com'è fatto un task id?** `generazione << 2 | slot`: il primo programma per
    ogni slot ha id 4, 5, 6, 7; il secondo in slot 0 ha id 8. Così un id
    vecchio non corrisponde mai al nuovo programma nello stesso slot.
46. **Come funziona l'attesa (SVC 14)?** La shell va in WAITING; quando il
    programma finisce il kernel scrive lo stato nel suo r0 salvato e la rimette
    READY.

### MPU e W^X

47. **Quali regioni usate?** 0 FLASH RO+X; 1 slot RW+XN; 2 stesso slot, solo
    sottoregioni del codice, RO+X per il task.
48. **Come funziona SRD?** 8 bit, uno per ottavo della regione; bit a 1 =
    sottoregione disabilitata, lì vale la regione con numero più basso.
    `SRD = ~((1 << n) - 1)`.
49. **Perché la regione 2 ha numero più alto?** Dove si sovrappone alla 1 deve
    vincere lei.
50. **Perché AP = 010 e non RO per tutti?** Il kernel deve poter scrivere nello
    slot (caricamento di un altro programma mentre questo è corrente).
51. **Perché riprogrammare la regione 2 a ogni context switch?** Ogni programma
    ha il suo slot e la sua dimensione del codice; per shell e idle va spenta,
    altrimenti resterebbe il codice del programma precedente accessibile.
52. **Perché la FLASH resta eseguibile per i task?** La shell è un task statico
    con il codice in FLASH; la FLASH non è scrivibile, quindi W^X non è violato.
53. **Cosa significano CFSR=0x82 e 0x1?** 0x82 = DACCVIOL (accesso dati vietato)
    + MMARVALID (MMFAR contiene l'indirizzo). 0x1 = IACCVIOL (fetch di
    istruzione vietato); per i fetch MMFAR non è valido.
54. **Perché `kernel_store` dà MemManage?** `0x20000000` è la partizione della
    shell: per il programma non c'è nessuna regione che la copra, e per il
    codice non privilegiato la mappa di default non vale (`PRIVDEFENA` vale solo
    per il privilegiato).
55. **Dove impostate `code_subregions` e perché lì?** Subito dopo
    `task_program_create`, ancora dentro la SVC: PendSV ha priorità più bassa e
    non può far partire il task prima che il campo sia scritto.
56. **Cosa è MSTKERR e perché quei fault sono irrecuperabili?** È un fault
    mentre l'hardware salva lo stack frame all'ingresso dell'eccezione: lo stato
    del task non è affidabile, quindi il codice dato lo tratta come
    irrecuperabile.

### Ciclo di vita, scheduler, UART

57. **Cosa succede quando un programma ritorna da main?** `_start` chiama
    `sys_exit` (SVC 4) → `task_finish_current` stampa `program X exited`, salva
    stato 0, libera lo slot, sveglia la shell.
58. **E quando fa fault?** `fault_dispatch` capisce che è un programma, stampa la
    riga del fault, chiama `task_fault_current` (stato -2, slot libero, shell
    sveglia).
59. **Perché la shell usa `task_delay(1)` quando non ci sono caratteri?**
    `sys_read` non blocca; senza attesa la shell consumerebbe tutta la CPU.
60. **Perché serve `uart_flush`?** Vedi sezione 9: `kprintf` scrive in polling
    dentro un'eccezione dove l'interrupt UART non può girare; senza flush i
    messaggi del kernel supererebbero i byte dei task ancora nel buffer.
61. **Perché il prompt non compare mentre il programma gira?** La shell è
    bloccata in `sys_program_wait` (WAITING) e riparte solo quando il programma
    finisce.
62. **Cosa succede se lancio un quinto programma con 4 slot occupati?** SVC 13
    restituisce -3 prima di toccare qualsiasi cosa; la shell stampa `error: no
    free slot`.
63. **Perché lo slot viene azzerato tutto (3072 byte) e non solo il BSS?**
    Azzera anche padding e resti del programma precedente, così il nuovo
    programma non vede dati vecchi.
64. **Come si debugga un programma caricato con GDB?** `make debug`, poi
    `gdb-multiarch build/scratch-os.axf`, `target remote :1234`,
    `add-symbol-file build/programs/thumb_ptr.elf 0x20003000` (indirizzo dello
    slot, non del file nell'immagine).
