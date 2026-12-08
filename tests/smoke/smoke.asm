; small program for "make test": macros, a conditional, a label table and a separate section
	.title	"smoke"
	.global	START,TABLE

ADD2	.macro	reg
	addk	2,:reg:
	.endm

	.text
START:	movi	12345678h,a0
	movi	0,a1
	.if	1
	movi	0BEEFh,b0
	.endif
LOOP:	ADD2	a1
	jruc	LOOP

	.sect	"TBL"
TABLE:	.long	START,LOOP,TABLE
	.word	1,2,3,0FFFFh
	.string	"SMOKE"
	.end
