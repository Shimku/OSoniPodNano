/* nanokern's vDSO: one loadable segment from file offset 0, so that
 * addresses in it are offsets in the image (musl: base = load - p_vaddr) */
SECTIONS
{
	. = SIZEOF_HEADERS;
	.hash		: { *(.hash) }			:text
	.dynsym		: { *(.dynsym) }
	.dynstr		: { *(.dynstr) }
	.dynamic	: { *(.dynamic) }		:text :dynamic
	.rodata		: { *(.rodata*) }		:text
	.text		: { *(.text*) }
	/DISCARD/	: { *(.data*) *(.bss*) *(.got*) *(.plt*) *(.ARM.exidx*) *(.ARM.extab*) *(.ARM.attributes) *(.comment) *(.note*) *(.gnu.hash) *(.gnu.version*) }
}
PHDRS
{
	text PT_LOAD FLAGS(5) FILEHDR PHDRS;
	dynamic PT_DYNAMIC FLAGS(4);
}
