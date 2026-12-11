PHDRS
{
  header       PT_LOAD;
  text         PT_LOAD;
  data         PT_LOAD;
  bss          PT_LOAD;
  got          PT_LOAD;
  footer       PT_LOAD;
}

SECTIONS
{
    . = 0x0000;
    __bin_start = .;

    .header : 
    {
        __header_start = .;
        *(.header)
        __header_end = .;
    } : header

    INCLUDE dmod-common.ld

    . = ALIGN(8);

    .text : 
    {
        __text_start = .;
        /* Xtensa: literal pools must precede the code that references them */
        *(.literal .literal.* .gnu.linkonce.literal.*)
        *(.text .text.* .gnu.linkonce.t.*);
        
        . = ALIGN(8);
        KEEP(*(.init));
        . = ALIGN(8);
        __preinit_array_start = .;
        KEEP(*(.preinit_array));
        . = ALIGN(8);
        __preinit_array_end = .;
        __init_array_start = .;
        KEEP(*(SORT(.init_array.*)));
        . = ALIGN(8);
        KEEP(*(.init_array));
        . = ALIGN(8);
        __init_array_end = .;
        KEEP(*(.fini));
        . = ALIGN(8);
        __fini_array_start = .;
        KEEP(*(.fini_array));
        . = ALIGN(8);
        __fini_array_end = .;
        KEEP(*(SORT(.fini_array.*)));
        . = ALIGN(8);
        __text_end = .;

        PROVIDE(__init_array_start = __init_array_start);
        PROVIDE(__init_array_end = __init_array_end);
        PROVIDE(__fini_array_start = __fini_array_start);
        PROVIDE(__fini_array_end = __fini_array_end);
    } : text

    .data : 
    {
        __data_start = .;
        *(.data .data.* .gnu.linkonce.d.*)
        __data_end = .;
    } : data

    .bss : 
    {
        __bss_start = .;
        *(.bss .bss.* .gnu.linkonce.b.*)
        __bss_end = .;
    } : bss

    /* The words that the linker reserves for a dynamic linker in front of the GOT (.got.plt: -1 and 0 on the RISC-V, the address
       of _DYNAMIC and zeros on the ARM and the x86_64) are not addresses in the module: they are kept out of the GOT, whose entries
       the loader relocates. A module is linked statically and has no PLT, so the section has nothing else. */
    .got.plt : 
    {
        *(.got.plt .igot.plt)
    } : got

    .got : 
    {
        __got_start = .;
        *(.got .got.*)
        __got_end = .;
    } : got

    __bin_end = .;
    __bin_size = __bin_end - __bin_start;

    .footer : 
    {
        PROVIDE(__footer_start = .);
        LONG(__header_start)
        LONG(SIZEOF(.header))
        LONG(__inputs_start)
        LONG(SIZEOF(.inputs))
        LONG(__outputs_start)
        LONG(SIZEOF(.outputs))
        LONG(__text_start)
        LONG(SIZEOF(.text))
        LONG(__data_start)
        LONG(SIZEOF(.data))
        LONG(__bss_start)
        LONG(SIZEOF(.bss))
        LONG(__got_start)
        LONG(SIZEOF(.got))
        LONG(__bin_start)
        LONG(__bin_size)
    } : footer

    . = ALIGN(8);
    .unwanted_sections : { *(.unwanted) }

    /DISCARD/ :
    {
        /* Discard Xtensa-specific metadata sections to prevent orphan placement */
        *(.xt.lit .xt.prop .xt.prop.*)
        *(.xtensa.info)
        /* Discard debug and exception unwinding sections */
        *(.comment .note .note.*)
        *(.ARM.exidx .ARM.extab)
        *(.eh_frame .eh_frame_hdr)
    }
}