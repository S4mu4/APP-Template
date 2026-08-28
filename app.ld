OUTPUT_FORMAT("elf32-xtensa-le")
OUTPUT_ARCH(xtensa)

/*
 * Custom linker script for ESP ELF loader compatibility.
 *
 * The ESP ELF loader (esp_elf.c) only maps these 5 section names:
 *   .text, .bss, .data, .rodata, .data.rel.ro
 *
 * Without this script, GCC emits subsections like .rodata.str1.4,
 * .data.rel.ro.local, .literal.funcname, etc.  R_XTENSA_RELATIVE
 * relocations that point into those unmapped subsections cause
 * esp_elf_map_sym() to return NULL, which crashes the loader.
 *
 * This script merges all subsections into the 5 recognized names and
 * places .got/.got.plt inside .data so GOT relocations map correctly.
 */

SECTIONS
{
    .text : {
        *(.text .text.*)
        *(.literal .literal.*)
        *(.plt)
        . = ALIGN(4);
    }

    .rodata : {
        *(.rodata .rodata.* .rodata1)
        . = ALIGN(4);
    }

    .data.rel.ro : {
        *(.data.rel.ro .data.rel.ro.* .data.rel.ro.local)
        . = ALIGN(4);
    }

    .data : {
        *(.data .data.*)
        *(.got .got.plt .got.*)
        . = ALIGN(4);
    }

    .bss (NOLOAD) : {
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
    }

    .rela.dyn : {
        *(.rela.dyn)
        . = ALIGN(4);
    }

    .rela.plt : {
        *(.rela.plt)
        . = ALIGN(4);
    }

    /DISCARD/ : {
        *(.comment)
        *(.dynamic)
        *(.dynsym)
        *(.dynstr)
        *(.hash .gnu.hash)
        *(.gnu.version .gnu.version_d .gnu.version_r)
        *(.note.gnu.build-id)
        *(.xt.lit .xt.prop .xtensa.info)
    }
}
