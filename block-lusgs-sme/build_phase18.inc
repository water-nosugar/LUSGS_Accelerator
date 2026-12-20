# Phase 18/19 mixed precision K=3 ablations on the 16r1 workspace.
extra=(-DCFD_P12=1 -DCFD_P12_CD=1 -DCFD_P13=1 -DCFD_P13_BCD=1 -DCFD_P14=1 -DCFD_P15=1 -DCFD_P16=1)
tuning=(-DP15_VEC=8 -DP15_UT=8 -DP15_NO_BRANCH=1 -DP15_SHORT=1 -DP15_FUTURE=6
        -DP15_MATRIX=1200 -DP15_HALF=1 -DP16_IO=3 -DP16_ZSTORE=1)
asm tails cfd_bsr_sme_p12_tails
asm prep6 cfd_bsr_sme_p6_prep -DCFD_SME_P8_KERNEL -DCFD_SME_P34_FP32=1 \
    -DCFD_P9=7 -DCFD_P9_C1=1 "${extra[@]}" "${tuning[@]}"
opts=(-DCFD_P17=1 -DCFD_P17_LEAN=1)
args=("${extra[@]}" "${opts[@]}" "${common[@]}" "${flags[@]}" -DCFD_P9=7 -DCFD_P9_B2=0 -DCFD_P9_C1=1
      '-DCFD_BSR_ARM_BACKEND="sme-p8d-g-a1-a2-b1-c1"' -DCFD_SME_P8=6)
asm solve32 cfd_bsr_sme_p34_solve -DCFD_SME_P34_FP32=1 -DCFD_SME_P7_KERNEL \
    -DCFD_SME_P8_KERNEL "${extra[@]}" "${tuning[@]}" "${opts[@]}" -DCFD_P17B=1 \
    -DP17B_COL=0 -DP17B_EDGE=2 -DP17B_DUAL=0
asm mixed cfd_bsr_sme_p18
asm pairs cfd_bsr_sme_p18 -DP18_PAIRS=1
objs=("$obj"/{tails,cfd_bsr_lusgs,cfd_bsr_sme_p34,base,vec,prep8,prep35,prep6,solve64,solve32}.o)
"$cc" "${args[@]}" -c src/cfd_bsr_lusgs.c -o "$obj/cfd_bsr_lusgs.o"
for variant in ${P18_VARIANTS:-c0e2 p18s p18v p18t p18tv p19a p19b p19c p18vm p19d p18vm64}; do
    extra_obj=("$obj/mixed.o")
    case "$variant" in
        p21)
            mode=(-DCFD_P18=1 -DCFD_P21=1 -DP21_FAST="${P21_FAST:-0}")
            if [[ ${P21_CD:-0} == 1 ]]; then mode+=(-DCFD_P21CD=1); fi
            python3 src/p21_extract.py > "$obj/p21_ref.inc"
            cxx=${ARM_CXX:-aarch64-linux-gnu-g++}
            "$cc" "${args[@]}" "${mode[@]}" -c src/cfd_bsr_sme_p34.c -o "$obj/cfd_bsr_sme_p34.o"
            if [[ ${P21_CD:-0} == 1 ]]; then
                source src/p21cd_compile.sh
                objs+=("$obj/edges.o")
            fi
            replay=("${extra[@]}" "${opts[@]}" "${flags[@]}" "${mode[@]}" -DCFD_P9=7 -DCFD_P9_C1=1
                    -DCFD_SME_P8=6 -I"$obj" -O3 -std=c++17 -ffp-contract=off -march=armv8.2-a+sve)
            "$cxx" "${replay[@]}" -c src/bench_p21.cpp -o "$obj/replay.o"
            "$cxx" "${replay[@]}" -DP21_LIVE -c src/bench_p21.cpp -o "$obj/live.o"
            "$("$cc" -print-prog-name=ar)" rcs "$bin/libp21.a" "${objs[@]}" "$obj"/{live,pairs}.o
            "$cxx" "${replay[@]}" -DP21_LIVE_TEST -static src/bench_p21.cpp "$bin/libp21.a" -lm -o "$bin/live_test"
            nm_tool=$("$cc" -print-prog-name=nm)
            "$cxx" -static "${objs[@]}" "$obj"/{replay,pairs}.o -lm -o "$obj/unpadded"
            addr=$("$nm_tool" "$obj/unpadded" | awk '$3=="sme_p14_t8" {print $1}')
            pad=$(((0x436118-16#$addr) & 65535))
            printf '.text\n.space %d\n.section .note.GNU-stack,"",%%progbits\n' "$pad" |
                "$cc" -x assembler -c -o "$obj/pad.o" -
            "$cxx" -static "${objs[@]:0:7}" "$obj/pad.o" "${objs[@]:7}" "$obj"/{replay,pairs}.o -lm -o "$bin/p21"
            "$nm_tool" "$bin/p21" | grep -E ' (sme_p14_t8|sve_p12_stagger|p18_f)$'
            continue ;;
        p20[abcde])
            case "$variant" in p20a) kind=1 ;; p20b) kind=2 ;; p20c) kind=3 ;; p20d) kind=4 ;; p20e) kind=5 ;; esac
            mode=(-DCFD_P18=1 -DCFD_P20="$kind")
            "$cc" "${args[@]}" "${mode[@]}" -march=armv8.2-a+sve -ffp-contract=fast \
                -fno-math-errno -c src/cfd_bsr_p20.c -o "$obj/compact.o"
            extra_obj+=("$obj/compact.o") ;;
        c0e2) mode=(); extra_obj=() ;;
        p18s) mode=(-DCFD_P18=1) ;;
        p18v|p18vm|p18vm64) mode=(-DCFD_P18=1); extra_obj=("$obj/pairs.o") ;;
        p18tv) mode=(-DCFD_P18=2); extra_obj=("$obj/pairs.o") ;;
        p18t) mode=(-DCFD_P18=2) ;;
        p19d) mode=(-DCFD_P18=2 -DCFD_P19=4)
            asm triples cfd_bsr_sme_p19
            extra_obj+=("$obj/triples.o") ;;
        p19a|p19b|p19c) mode=(-DCFD_P18=2)
            case "$variant" in
                p19a) mode+=(-DCFD_P19=1) ;;
                p19b) mode+=(-DCFD_P19=2) ;;
                p19c) mode+=(-DCFD_P19=3) ;;
            esac
            "$cc" "${args[@]}" "${mode[@]}" -march=armv8.2-a+sve -c src/cfd_bsr_p19.c -o "$obj/triples.o"
            extra_obj+=("$obj/triples.o") ;;
        *) exit 2 ;;
    esac
    for c in cfd_bsr_sme_p34 bench_k3_pool; do
        "$cc" "${args[@]}" "${mode[@]}" -c "src/$c.c" -o "$obj/$c.o"
    done
    link=("${objs[@]}")
    if [[ $variant == p18vm* ]]; then
        # Match the frozen T8 and inverse offsets modulo 4 or 64 KiB.
        nm_tool=$("$cc" -print-prog-name=nm)
        "$cc" -static "${objs[@]}" "$obj/bench_k3_pool.o" "${extra_obj[@]}" -lm -o "$obj/unpadded"
        addr=$("$nm_tool" "$obj/unpadded" | awk '$3=="sme_p14_t8" {print $1}')
        mask=4095
        if [[ $variant == p18vm64 ]]; then mask=65535; fi
        pad=$(((0x436118-16#$addr) & mask))
        printf '.text\n.space %d\n.section .note.GNU-stack,"",%%progbits\n' "$pad" |
            "$cc" -x assembler -c -o "$obj/pad.o" -
        link=("${objs[@]:0:7}" "$obj/pad.o" "${objs[@]:7}")
    fi
    "$cc" -static "${link[@]}" "$obj/bench_k3_pool.o" "${extra_obj[@]}" -lm -o "$bin/$variant"
    if [[ $variant == p18vm* ]]; then
        addr=$("$nm_tool" "$bin/$variant" | awk '$3=="sme_p14_t8" {print $1}')
        (( ((16#$addr-0x436118) & mask)==0 ))
    fi
    if [[ $variant == p20* ]]; then
        "$cc" "${args[@]}" "${mode[@]}" src/test_p20.c "${objs[@]}" "${extra_obj[@]}" -lm -o "$bin/test-$variant"
    elif [[ $variant != c0e2 ]]; then
        "$cc" "${args[@]}" "${mode[@]}" src/test_bsr_k3_pool.c "${objs[@]}" "${extra_obj[@]}" -lm -o "$bin/test-$variant"
    fi
done
