ENTRY(parse_record)
SECTIONS {
    . = 0x70000;
    .parser : { *(.text.entry) *(.text*) *(.rodata*) }
    ASSERT(parse_record == 0x70000, "unexpected parser entry")
    ASSERT(SIZEOF(.parser) <= 4096, "parser exceeds mapping")
}
