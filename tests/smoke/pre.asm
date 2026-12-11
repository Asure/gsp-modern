#*************************************************************
* local labels, as the Midway sources write them
SUBRP	.macro	name
:name:
	.endm
	.asg	8,#OFF
#lp	dsj	a0,#lp
	jruc	#done
	movi	>1000100,a7,L		;>not touched
	.if	0
#done	nop
	.endif
#done	andi	>803f,a4
	.string	"#lp >12"
	.word	#OFF,5>4
	move	a0,@>1e00000
#*************************************************************
#lp	jruc	#lp
	jruc	#lp
#lp	callr	#sub
#*************************************************************
 SUBRP	#sub
	rets
