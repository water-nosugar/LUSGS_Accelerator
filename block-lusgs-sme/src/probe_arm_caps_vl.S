.text
.global probe_rdvl_bytes
.type probe_rdvl_bytes,%function
probe_rdvl_bytes:
    rdvl x0, #1
    ret
.size probe_rdvl_bytes, .-probe_rdvl_bytes

.global probe_rdsvl_bytes
.type probe_rdsvl_bytes,%function
probe_rdsvl_bytes:
    rdsvl x0, #1
    ret
.size probe_rdsvl_bytes, .-probe_rdsvl_bytes

.section .note.GNU-stack,"",%progbits
