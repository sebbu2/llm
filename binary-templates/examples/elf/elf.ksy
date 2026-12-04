meta:
  id: elf
  title: Executable and Linkable Format
  license: CC0-1.0
  ks-version: '0.11'
  xref:
    justsolve: Executable_and_Linkable_Format
    mime:
      - application/x-elf
      - application/x-coredump
      - application/x-executable
      - application/x-object
      - application/x-sharedlib
    pronom:
      - fmt/688
      - fmt/689
      - fmt/690
      - fmt/691
    wikidata: Q1343830
  endian: le
seq:
  - id: magic
    type: bytes
    size: '4'
    doc: 'File identification, must be 0x7f + "ELF".'
    contents:
      - 127
      - ELF
  - id: bits
    type: u1
    enum: bits
    doc: |-
      File class: designates target machine word size (32 or 64
      bits). The size of many integer fields in this format will
      depend on this setting.
  - id: endian
    type: u1
    enum: endian
    doc: Endianness used for all integers.
  - id: ei_version
    type: u1
    doc: ELF header version.
  - id: abi
    type: u1
    enum: os_abi
    doc: |-
      Specifies which OS- and ABI-related extensions will be used
      in this ELF file.
  - id: abi_version
    type: u1
    doc: |-
      Version of ABI targeted by this ELF file. Interpretation
      depends on `abi` attribute.
  - id: pad
    contents:
      - 0
      - 0
      - 0
      - 0
      - 0
      - 0
      - 0
  - id: header
    type: endian_elf
enums:
  bits:
    1: b32
    2: b64
  endian:
    1: le
    2: be
  os_abi:
    0: system_v
    1: hp_ux
    2: netbsd
    3: gnu
    6: solaris
    7: aix
    8: irix
    9: freebsd
    10: tru64
    11: modesto
    12: openbsd
    13: openvms
    14: nsk
    15: aros
    16: fenixos
    17: cloudabi
    18: openvos
    51: cuda
    64: arm_aeabi
    65: arm_fdpic
    66: amdgpu_mesa3d
    97: arm
    255: standalone
  obj_type:
    0: no_file_type
    1: relocatable
    2: executable
    3: shared
    4: core
  machine:
    0: no_machine
    1: m32
    2: sparc
    3: i386
    4: m68k
    5: m88k
    6: iamcu
    7: i860
    8: mips
    9: s370
    10: mips_rs3_le
    11: old_sparc_v9
    15: parisc
    17: vpp500
    18: sparc32plus
    19: i960
    20: powerpc
    21: powerpc64
    22: s390
    23: spu
    36: v800
    37: fr20
    38: rh32
    39: mcore
    40: arm
    41: old_alpha
    42: superh
    43: sparc_v9
    44: tricore
    45: arc
    46: h8_300
    47: h8_300h
    48: h8s
    49: h8_500
    50: ia_64
    51: mips_x
    52: coldfire
    53: m68hc12
    54: mma
    55: pcp
    56: ncpu
    57: ndr1
    58: starcore
    59: me16
    60: st100
    61: tinyj
    62: x86_64
    63: pdsp
    64: pdp10
    65: pdp11
    66: fx66
    67: st9plus
    68: st7
    69: m68hc16
    70: m68hc11
    71: m68hc08
    72: m68hc05
    73: svx
    74: st19
    75: vax
    76: cris
    77: javelin
    78: firepath
    79: zsp
    80: mmix
    81: huany
    82: prism
    83: avr
    84: fr30
    85: d10v
    86: d30v
    87: v850
    88: m32r
    89: mn10300
    90: mn10200
    91: picojava
    92: or1k
    93: arc_compact
    94: xtensa
    95: videocore
    96: tmm_gpp
    97: ns32k
    98: tpc
    99: snp1k
    100: st200
    101: ip2k
    102: max
    103: cr
    104: f2mc16
    105: msp430
    106: blackfin
    107: se_c33
    108: sep
    109: arca
    110: unicore
    111: excess
    112: dxp
    113: altera_nios2
    114: crx
    115: xgate
    116: c166
    117: m16c
    118: dspic30f
    119: freescale_ce
    120: m32c
    131: tsk3000
    132: rs08
    133: sharc
    134: ecog2
    135: score7
    136: dsp24
    137: videocore3
    138: latticemico32
    139: se_c17
    140: ti_c6000
    141: ti_c2000
    142: ti_c5500
    143: ti_arp32
    144: ti_pru
    160: mmdsp_plus
    161: cypress_m8c
    162: r32c
    163: trimedia
    164: qdsp6
    165: i8051
    166: stxp7x
    167: nds32
    168: ecog1x
    169: maxq30
    170: ximo16
    171: manik
    172: cray_nv2
    173: rx
    174: metag
    175: mcst_elbrus
    176: ecog16
    177: cr16
    178: etpu
    179: sle9x
    180: l1om
    181: k1om
    182: intel182
    183: aarch64
    184: arm184
    185: avr32
    186: stm8
    187: tile64
    188: tilepro
    189: microblaze
    190: cuda
    191: tilegx
    192: cloudshield
    193: corea_1st
    194: corea_2nd
    195: arc_compact2
    196: open8
    197: rl78
    198: videocore5
    199: renesas_78k0r
    200: freescale_56800ex
    201: ba1
    202: ba2
    203: xcore
    204: mchp_pic
    205: intelgt
    206: intel206
    207: intel207
    208: intel208
    209: intel209
    210: km32
    211: kmx32
    212: kmx16
    213: kmx8
    214: kvarc
    215: cdp
    216: coge
    217: cool
    218: norc
    219: csr_kalimba
    220: z80
    221: visium
    222: ft32
    223: moxie
    224: amdgpu
    243: riscv
    244: lanai
    245: ceva
    246: ceva_x2
    247: bpf
    248: graphcore_ipu
    249: img1
    250: nfp
    251: ve
    252: csky
    253: arc_compact3_64
    254: mcs6502
    255: arc_compact3
    256: kvx
    257: wdc_65816
    258: loongarch
    259: kf32
    260: u16_u8core
    261: tachyum
    262: nxp_56800ef
    263: sbf
    264: ai_engine
    265: sima_mla
    266: bang
    267: loonggpu
    268: sw64
    269: ai_engine_ctrlcode
    270: ppu
    4183: avr_old
    4185: msp430_old
    4643: adapteva_epiphany
    9520: mt
    13104: cygnus_fr30
    16727: webassembly
    18056: xc16x
    19951: s12z
    21569: cygnus_frv
    23205: dlx
    30288: cygnus_d10v
    30326: cygnus_d30v
    33303: ip2k_old
    36901: cygnus_powerpc
    36902: alpha
    36929: cygnus_m32r
    36992: cygnus_v850
    41872: s390_old
    43975: xtensa_old
    44357: xstormy16
    47787: microblaze_old
    48879: cygnus_mn10300
    57005: cygnus_mn10200
    65200: m32c_old
    65210: iq2000
    65211: nios32
    61453: cygnus_mep
    65261: moxie_old
  ph_type:
    0: null_type
    1: load
    2: dynamic
    3: interp
    4: note
    5: shlib
    6: phdr
    7: tls
    1684333904: sunw_unwind
    1685382480: gnu_eh_frame
    1685382481: gnu_stack
    1685382482: gnu_relro
    1685382483: gnu_property
    1685382484: gnu_sframe
    1694766464: pax_flags
    1705237477: openbsd_mutable
    1705237478: openbsd_randomize
    1705237479: openbsd_wxneeded
    1705237480: openbsd_nobtcfi
    1705237481: openbsd_syscalls
    1705253862: openbsd_bootdata
    1879048183: sunw_sysstat_zone
    1879048184: sunw_sysstat
    1879048185: sunw_reserve
    1879048186: sunw_bss
    1879048187: sunw_stack
    1879048188: sunw_dtrace
    1879048189: sunw_cap
    1879048192: arm_archext
    1879048193: arm_exidx
    1879048194: aarch64_memtag_mte
    1879048195: riscv_attributes
  sh_type:
    0: null_type
    1: progbits
    2: symtab
    3: strtab
    4: rela
    5: hash
    6: dynamic
    7: note
    8: nobits
    9: rel
    10: shlib
    11: dynsym
    14: init_array
    15: fini_array
    16: preinit_array
    17: group
    18: symtab_shndx
    19: relr
    1610612737: android_rel
    1610612738: android_rela
    1879000832: gnu_incremental_inputs
    1879002112: llvm_odrtab
    1879002113: llvm_linker_options
    1879002115: llvm_addrsig
    1879002116: llvm_dependent_libraries
    1879002117: llvm_sympart
    1879002118: llvm_part_ehdr
    1879002119: llvm_part_phdr
    1879002120: llvm_bb_addr_map_v0
    1879002121: llvm_call_graph_profile
    1879002122: llvm_bb_addr_map
    1879002123: llvm_offloading
    1879002124: llvm_lto
    1879002125: llvm_jt_sizes
    1879002126: llvm_cfi_jump_table
    1879002127: llvm_call_graph
    1879002128: llvm_dyndbg_elf
    1879047936: android_relr
    1879048171: sunw_ctf
    1879048172: sunw_symnsort
    1879048173: sunw_phname
    1879048174: sunw_ancillary
    1879048175: sunw_capchain
    1879048176: sunw_capinfo
    1879048177: sunw_symsort
    1879048178: sunw_tlssort
    1879048179: sunw_ldynsym
    1879048180: gnu_sframe
    1879048181: gnu_attributes
    1879048182: gnu_hash
    1879048183: gnu_liblist
    1879048184: checksum
    1879048185: gnu_object_only
    1879048186: sunw_move
    1879048187: sunw_comdat
    1879048188: sunw_syminfo
    1879048189: gnu_verdef
    1879048190: gnu_verneed
    1879048191: gnu_versym
    1879048192: sparc_gotdata
    1879048193: x86_64_unwind
    1879048194: arm_preemptmap
    1879048195: arm_attributes
    1879048196: arm_debugoverlay
    1879048197: arm_overlaysection
    1879048199: aarch64_memtag_globals_static
    1879048200: aarch64_memtag_globals_dynamic
  version_index_special:
    0: local
    1: global_symbol
    65281: eliminate
  symbol_visibility:
    0: default
    1: internal
    2: hidden
    3: protected
    4: exported
    5: singleton
    6: eliminate
  symbol_binding:
    0: local
    1: global_symbol
    2: weak
    10: os10
    11: os11
    12: os12
    13: proc13
    14: proc14
    15: proc15
  symbol_type:
    0: no_type
    1: object
    2: func
    3: section
    4: file
    5: common
    6: tls
    8: relc
    9: srelc
    10: gnu_ifunc
    11: os11
    12: os12
    13: proc13
    14: proc14
    15: proc15
  section_header_idx_special:
    0: undefined
    65280: before
    65281: after
    65282: amd64_lcommon
    65343: sunw_ignore
    65521: abs
    65522: common
    65535: xindex
  dynamic_array_tags:
    0: 'null'
    1: needed
    2: pltrelsz
    3: pltgot
    4: hash
    5: strtab
    6: symtab
    7: rela
    8: relasz
    9: relaent
    10: strsz
    11: syment
    12: init
    13: fini
    14: soname
    15: rpath
    16: symbolic
    17: rel
    18: relsz
    19: relent
    20: pltrel
    21: debug
    22: textrel
    23: jmprel
    24: bind_now
    25: init_array
    26: fini_array
    27: init_arraysz
    28: fini_arraysz
    29: runpath
    30: flags
    32: preinit_array
    33: preinit_arraysz
    34: symtab_shndx
    35: relrsz
    36: relr
    37: relrent
    1610612749: sunw_auxiliary
    1610612750: sunw_rtldinf
    1610612751: sunw_filter
    1610612752: sunw_cap
    1610612753: sunw_symtab
    1610612754: sunw_symsz
    1610612755: sunw_sortent
    1610612756: sunw_symsort
    1610612757: sunw_symsortsz
    1610612758: sunw_tlssort
    1610612759: sunw_tlssortsz
    1610612760: sunw_capinfo
    1610612761: sunw_strpad
    1610612762: sunw_capchain
    1610612763: sunw_ldmach
    1610612764: sunw_symtab_shndx
    1610612765: sunw_capchainent
    1610612766: sunw_deferred
    1610612767: sunw_capchainsz
    1610612768: sunw_phname
    1610612769: sunw_parent
    1610612771: sunw_sx_aslr
    1610612773: sunw_relax
    1610612775: sunw_kmod
    1610612777: sunw_sx_nxheap
    1610612779: sunw_sx_nxstack
    1610612781: sunw_sx_adiheap
    1610612783: sunw_sx_adistack
    1610612785: sunw_sx_ssbd
    1610612786: sunw_symnsort
    1610612787: sunw_symnsortsz
    1879047668: gnu_flags_1
    1879047669: gnu_prelinked
    1879047670: gnu_conflictsz
    1879047671: gnu_liblistsz
    1879047672: checksum
    1879047673: pltpadsz
    1879047674: moveent
    1879047675: movesz
    1879047676: feature_1
    1879047677: posflag_1
    1879047678: syminsz
    1879047679: syminent
    1879047925: gnu_hash
    1879047926: tlsdesc_plt
    1879047927: tlsdesc_got
    1879047928: gnu_conflict
    1879047929: gnu_liblist
    1879047930: config
    1879047931: depaudit
    1879047932: audit
    1879047933: pltpad
    1879047934: movetab
    1879047935: syminfo
    1879048176: versym
    1879048185: relacount
    1879048186: relcount
    1879048187: flags_1
    1879048188: verdef
    1879048189: verdefnum
    1879048190: verneed
    1879048191: verneednum
    1879048193: sparc_register
    117440513: deprecated_sparc_register
    2147483645: auxiliary
    2147483646: used
    2147483647: filter
types:
  phdr_type_flags:
    seq: []
  section_header_flags:
    seq: []
  dt_flag_values:
    seq: []
  dt_flag_1_values:
    seq: []
  endian_elf:
    seq:
      - id: e_type
        type: u2
        enum: obj_type
      - id: machine
        type: u2
        enum: machine
      - id: e_version
        type: u4
      - id: entry_point
        type:
          switch-on: _root.bits
          cases:
            '''bits::b32''': u4
            '''bits::b64''': u8
      - id: ofs_program_headers
        type:
          switch-on: _root.bits
          cases:
            '''bits::b32''': u4
            '''bits::b64''': u8
      - id: ofs_section_headers
        type:
          switch-on: _root.bits
          cases:
            '''bits::b32''': u4
            '''bits::b64''': u8
      - id: flags
        type: bytes
        size: '4'
      - id: e_ehsize
        type: u2
      - id: program_header_size
        type: u2
      - id: num_program_headers
        type: u2
      - id: section_header_size
        type: u2
      - id: num_section_headers
        type: u2
      - id: section_names_idx
        type: u2
instances:
  read:
    value: 'value & (4 != 0)'
  write:
    doc: Writable during execution
    value: 'value & (1 != 0)'
  execute:
    value: 'value & (1 != 0)'
  mask_proc:
    doc: Processor-specific semantics
    value: 'value & (0xf0000000 != 0)'
  alloc:
    doc: Occupies memory during execution
    value: 'value & (2 != 0)'
  exec_instr:
    doc: Executable machine instructions
    value: 'value & (4 != 0)'
  merge:
    doc: Data in this section can be merged to eliminate duplication
    value: 'value & (0x10 != 0)'
  strings:
    doc: Contains null-terminated character strings
    value: 'value & (0x20 != 0)'
  info_link:
    doc: |
      Section header's `sh_info` field holds a section header table index
    value: 'value & (0x40 != 0)'
  link_order:
    doc: Preserve section ordering when linking
    value: 'value & (0x80 != 0)'
  os_nonconforming:
    doc: Special OS-specific handling required
    value: 'value & (0x100 != 0)'
  group:
    doc: 'Set `RTLD_GROUP` for this object.'
    value: 'value & (4 != 0)'
  tls:
    doc: |
      Thread-local storage section (`.tbss` or `.tdata` according to [ELF
      Handling For Thread-Local
      Storage](https://www.akkadia.org/drepper/tls.pdf))
    value: 'value & (0x400 != 0)'
  compressed:
    doc: Section with compressed data
    value: 'value & (0x800 != 0)'
  mask_os:
    doc: OS-specific semantics
    value: 'value & (0xff00000 != 0)'
  retain:
    doc: Section should not be garbage collected by the linker
    value: 'value & (0x200000 != 0)'
  gnu_mbind:
    doc: Mbind section
    value: 'value & (0x1000000 != 0)'
  ordered:
    doc: |
      Special ordering requirement (Solaris)

      From <https://docs.oracle.com/en/operating-systems/solaris/oracle-solaris/11.4/linkers-libraries/section-headers.html#GUID-2CBE4879-2E76-426E-BB7F-CF0CB1D87C52__CHAPTER6-10675>:

      > `SHF_ORDERED` is an older version of the functionality provided by
      > `SHF_LINK_ORDER`, and has been superseded by `SHF_LINK_ORDER`.
      > `SHF_ORDERED` is no longer supported.
    value: 'value & (0x40000000 != 0)'
  exclude:
    doc: 'Section is excluded unless referenced or allocated (Solaris)'
    value: 'value & (0x80000000 != 0)'
  origin:
    doc: |
      `$ORIGIN` must be handled.
    value: 'value & (0x80 != 0)'
  symbolic:
    doc: symbolic linking
    value: 'value & (2 != 0)'
  textrel:
    doc: relocation entries might request modifications to a non-writable segment
    value: 'value & (4 != 0)'
  bind_now:
    doc: |
      all relocations for this object must be processed before returning
      control to the program
    value: 'value & (8 != 0)'
  static_tls:
    doc: object uses static thread-local storage scheme
    value: 'value & (0x10 != 0)'
  now:
    doc: 'Set `RTLD_NOW` for this object.'
    value: 'value & (1 != 0)'
  rtld_global:
    doc: 'Set `RTLD_GLOBAL` for this object.'
    value: 'value & (2 != 0)'
  no_delete:
    doc: 'Set `RTLD_NODELETE` for this object.'
    value: 'value & (8 != 0)'
  load_fltr:
    doc: Trigger filtee loading at runtime.
    value: 'value & (0x10 != 0)'
  init_first:
    doc: 'Set `RTLD_INITFIRST` for this object.'
    value: 'value & (0x20 != 0)'
  no_open:
    doc: 'Set `RTLD_NOOPEN` for this object.'
    value: 'value & (0x40 != 0)'
  direct:
    doc: Direct binding enabled.
    value: 'value & (0x100 != 0)'
  trans:
    value: 'value & (0x200 != 0)'
  interpose:
    doc: Object is used to interpose.
    value: 'value & (0x400 != 0)'
  no_def_lib:
    doc: Ignore the default library search path.
    value: 'value & (0x800 != 0)'
  no_dump:
    doc: 'Object can''t be dldump''ed.'
    value: 'value & (0x1000 != 0)'
  conf_alt:
    doc: Configuration alternative created.
    value: 'value & (0x2000 != 0)'
  end_filtee:
    doc: Filtee terminates filters search.
    value: 'value & (0x4000 != 0)'
  disp_rel_dne:
    doc: 'Displacement relocation done (applied at build time).'
    value: 'value & (0x8000 != 0)'
  disp_rel_pnd:
    doc: 'Displacement relocation pending (applied at runtime).'
    value: 'value & (0x10000 != 0)'
  no_direct:
    doc: Object contains non-direct bindings.
    value: 'value & (0x20000 != 0)'
  ign_mul_def:
    value: 'value & (0x40000 != 0)'
  no_ksyms:
    value: 'value & (0x80000 != 0)'
  no_hdr:
    value: 'value & (0x100000 != 0)'
  edited:
    doc: Object is modified after built.
    value: 'value & (0x200000 != 0)'
  no_reloc:
    value: 'value & (0x400000 != 0)'
  sym_intpose:
    doc: Object has individual symbol interposers.
    value: 'value & (0x800000 != 0)'
  glob_audit:
    doc: Global auditing required.
    value: 'value & (0x1000000 != 0)'
  singleton:
    doc: Singleton symbols are used.
    value: 'value & (0x2000000 != 0)'
  stub:
    doc: |
      Object is a stub.
      See [Stub Objects](https://docs.oracle.com/en/operating-systems/solaris/oracle-solaris/11.4/linkers-libraries/stub-objects.html).
    value: 'value & (0x4000000 != 0)'
  pie:
    doc: 'Object is a Position Independent Executable (PIE).'
    value: 'value & (0x8000000 != 0)'
  kmod:
    doc: Object is a kernel module.
    value: 'value & (0x10000000 != 0)'
  weak_filter:
    doc: Object is a weak standard filter.
    value: 'value & (0x20000000 != 0)'
  no_common:
    doc: No COMMON symbols exist.
    value: 'value & (0x40000000 != 0)'
  program_headers:
    pos: ofs_program_headers
    type: program_header
  section_headers:
    pos: ofs_section_headers
    type: section_header
  section_names:
    pos: 'section_headers[section_names_idx].ofs_body'
    type: strings_struct
  sh_idx_lo_reserved:
    value: '0xff00'
  sh_idx_lo_proc:
    value: '0xff00'
  sh_idx_hi_proc:
    value: '0xff1f'
  sh_idx_lo_os:
    value: '0xff20'
  sh_idx_hi_os:
    value: '0xff3f'
  sh_idx_hi_reserved:
    value: '0xffff'
