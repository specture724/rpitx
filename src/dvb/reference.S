	.arm
	.syntax divided
#ifdef DVBS2
	.include "dvbs2arm_1v30.s"
#else
	.include "dvbsenco8.s"
#endif
	.section .note.GNU-stack,"",%progbits
