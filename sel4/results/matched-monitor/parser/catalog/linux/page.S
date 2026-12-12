.section .catalog_parser,"ax",@progbits
.global parse_record
.type parse_record,@function
parse_record:
.incbin "parser.bin"
.size parse_record,.-parse_record
.section .note.GNU-stack,"",@progbits
