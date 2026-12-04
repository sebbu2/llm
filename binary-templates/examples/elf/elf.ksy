meta:
  id: elf
  title: Decode the ELF format for both 32/64 bit in big/little
  ks-version: '0.11'
  endian: le
seq:
  - id: warnings
    type: s4
  - id: temp_warning
    type: string
  - id: sec_tbl_elem
    type: s4
    repeat: expr
    repeat-expr: '0xff'
  - id: VAddr32
    type: string
  - id: ReservedSectionName
    type: string
  - id: DynamicType
    type: string
  - id: ProgramType
    type: string
  - id: KNOWN_SHF_FLAG_COUNT
    type: sht_flag_e
  - id: KNOWN_SHF_FLAGS
    type: sht_flag_e
    repeat: expr
    repeat-expr: KNOWN_SHF_FLAG_COUNT
  - id: SectionFlagName
    type: string
  - id: SectionName
    type: string
  - id: SectionName64
    type: string
  - id: SymbolName
    type: string
  - id: SymInfoEnums
    type: string
  - id: SymbolName64
    type: string
  - id: FindNamedSection
    type: s4
  - id: dt_symtab_offset
    type: u4
  - id: dt_symtab_entries
    type: u4
  - id: dt_strtab_offset
    type: u4
enums:
  ei_class_2_e:
    ELFCLASSNONE: 0
    ELFCLASS32: 1
    ELFCLASS64: 2
    ELFCLASSNUM: 3
  ei_data_e:
    ELFDATANONE: 0
    ELFDATA2LSB: 1
    ELFDATA2MSB: 2
    ELFDATANUM: 3
  ei_version_e:
    E_NONE: 0
    E_CURRENT: 1
    E_NUM: 2
  ei_osabi_e:
    ELFOSABI_NONE: 0
    ELFOSABI_HPUX: 1
    ELFOSABI_NETBSD: 2
    ELFOSABI_LINUX: 3
    ELFOSABI_SOLARIS: 6
    ELFOSABI_AIX: 7
    ELFOSABI_IRIX: 8
    ELFOSABI_FREEBSD: 9
    ELFOSABI_TRU64: 10
    ELFOSABI_MODESTO: 11
    ELFOSABI_OPENBSD: 12
    ELFOSABI_OPENVMS: 13
    ELFOSABI_NSK: 14
    ELFOSABI_AROS: 15
    ELFOSABI_ARM_AEABI: 64
    ELFOSABI_ARM: 97
    ELFOSABI_STANDALONE: 255
  e_machine32_e:
    EM_NONE: 0
    EM_M32: 1
    EM_SPARC: 2
    EM_386: 3
    EM_68K: 4
    EM_88K: 5
    reserved6: 6
    EM_860: 7
    EM_MIPS: 8
    EM_S370: 9
    EM_MIPS_RS3_LE: 10
    reserved11: 11
    reserved12: 12
    reserved13: 13
    reserved14: 14
    EM_PARISC: 15
    reserved16: 16
    EM_VPP500: 17
    EM_SPARC32PLUS: 18
    EM_960: 19
    EM_PPC: 20
    EM_PPC64: 21
    EM_S390: 22
    reserved23: 23
    reserved24: 24
    reserved25: 25
    reserved26: 26
    reserved27: 27
    reserved28: 28
    reserved29: 29
    reserved30: 30
    reserved31: 31
    reserved32: 32
    reserved33: 33
    reserved34: 34
    reserved35: 35
    EM_V800: 36
    EM_FR20: 37
    EM_RH32: 38
    EM_RCE: 39
    EM_ARM: 40
    EM_ALPHA: 41
    EM_SH: 42
    EM_SPARCV9: 43
    EM_TRICORE: 44
    EM_ARC: 45
    EM_H8_300: 46
    EM_H8_300H: 47
    EM_H8S: 48
    EM_H8_500: 49
    EM_IA_64: 50
    EM_MIPS_X: 51
    EM_COLDFIRE: 52
    EM_68HC12: 53
    EM_MMA: 54
    EM_PCP: 55
    EM_NCPU: 56
    EM_NDR1: 57
    EM_STARCORE: 58
    EM_ME16: 59
    EM_ST100: 60
    EM_TINYJ: 61
    EM_X86_64: 62
    EM_PDSP: 63
    EM_PDP10: 64
    EM_PDP11: 65
    EM_FX66: 66
    EM_ST9PLUS: 67
    EM_ST7: 68
    EM_68HC16: 69
    EM_68HC11: 70
    EM_68HC08: 71
    EM_68HC05: 72
    EM_SVX: 73
    EM_ST19: 75
    EM_CRIS: 76
    EM_JAVELIN: 77
    EM_FIREPATH: 78
    EM_ZSP: 79
    EM_MMIX: 80
    EM_HUANY: 81
    EM_PRISM: 82
    EM_AVR: 83
    EM_FR30: 84
    EM_D10V: 85
    EM_D30V: 86
    EM_V850: 87
    EM_M32R: 88
    EM_MN10300: 89
    EM_MN10200: 90
    EM_PJ: 91
    EM_OPENRISC: 92
    EM_ARC_A5: 93
    EM_XTENSA: 94
    EM_VIDEOCORE: 95
    EM_TMM_GPP: 96
    EM_NS32K: 97
    EM_TPC: 98
    EM_SNP1K: 99
    EM_ST200: 100
    EM_IP2K: 101
    EM_MAX: 102
    EM_CR: 103
    EM_F2MC16: 104
    EM_MSP430: 105
    EM_BLACKFIN: 106
    EM_SE_C33: 107
    EM_SEP: 108
    EM_ARCA: 109
    EM_UNICORE: 110
  e_version32_e:
    EV_NONE: 0
    EV_CURRENT: 1
  p_type32_e:
    PT_NULL: 0
    PT_LOAD: 1
    PT_DYNAMIC: 2
    PT_INTERP: 3
    PT_NOTE: 4
    PT_SHLIB: 5
    PT_PHDR: 6
    PT_TLS: 7
    PT_NUM: 8
    PT_LOOS: 1610612736
    PT_GNU_EH_FRAME: 1685382480
    PT_GNU_STACK: 1685382481
    PT_GNU_RELRO: 1685382482
    PT_LOSUNW: 1879048186
    PT_SUNWBSS: 1879048186
    PT_SUNWSTACK: 1879048187
    PT_HISUNW: 1879048191
    PT_HIOS: 1879048191
    PT_LOPROC: 1879048192
    PT_HIPROC: 2147483647
    PT_SHT_ARM_EXIDX: 1879048193
    PT_SHT_ARM_PREEMPTMAP: 1879048194
    PT_SHT_ARM_ATTRIBUTES: 1879048195
    PT_SHT_ARM_DEBUGOVERLAY: 1879048196
    PT_SHT_ARM_OVERLAYSECTION: 1879048197
  p_flags32_e:
    PF_None: 0
    PF_Exec: 1
    PF_Write: 2
    PF_Write_Exec: 3
    PF_Read: 4
    PF_Read_Exec: 5
    PF_Read_Write: 6
    PF_Read_Write_Exec: 7
  s_name32_e:
    SHN_UNDEF: 0
    SHN_LORESERVE: 65280
    SHN_LOPROC: 65280
    SHN_BEFORE: 65280
    SHN_AFTER: 65281
    SHN_HIPROC: 65311
    SHN_LOOS: 65312
    SHN_HIOS: 65343
    SHN_ABS: 65521
    SHN_COMMON: 65522
    SHN_XINDEX: 65535
    SHN_HIRESERVE: 65535
  s_type32_e:
    SHT_NULL: 0
    SHT_PROGBITS: 1
    SHT_SYMTAB: 2
    SHT_STRTAB: 3
    SHT_RELA: 4
    SHT_HASH: 5
    SHT_DYNAMIC: 6
    SHT_NOTE: 7
    SHT_NOBITS: 8
    SHT_REL: 9
    SHT_SHLIB: 10
    SHT_DYNSYM: 11
    SHT_INIT_ARRAY: 14
    SHT_FINI_ARRAY: 15
    SHT_PREINIT_ARRAY: 16
    SHT_GROUP: 17
    SHT_SYMTAB_SHNDX: 18
    SHT_NUM: 19
    SHT_LOOS: 1610612736
    SHT_GNU_ATTRIBUTES: 1879048181
    SHT_GNU_HASH: 1879048182
    SHT_GNU_LIBLIST: 1879048183
    SHT_CHECKSUM: 1879048184
    SHT_LOSUNW: 1879048186
    SHT_SUNW_move: 1879048186
    SHT_SUNW_COMDAT: 1879048187
    SHT_SUNW_syminfo: 1879048188
    SHT_GNU_verdef: 1879048189
    SHT_GNU_verdneed: 1879048190
    SHT_GNY_versym: 1879048191
    SHT_HISUNW: 1879048191
    SHT_HIOS: 1879048191
    SHT_LOPROC: 1879048192
    SHT_HIPROC: 2147483647
    SHT_LOUSER: 2147483648
    SHT_HIUSER: 2415919103
types:
  e_ident_t_c0:
    seq: []
  e_ident_t_c1:
    seq: []
  e_ident_t:
    seq:
      - type: e_ident_t_c0
        if: "Strcmp(file_identification, \"\x7FELF\")"
      - type: e_ident_t_c1
        if: ei_data == ELFDATA2LSB
  d_type32_e:
    seq: []
  d_type64_e:
    seq: []
  Elf32_Dyn_t_fixed:
    seq: []
  s_name32_t:
    seq: []
  section_table_entry32_t_c0:
    seq: []
  section_table_entry32_t:
    seq:
      - type: section_table_entry32_t_c0
        if: s_offset > FileSize() or s_offset + s_size > FileSize()
  sym_name32_t:
    seq: []
  sym_info_t_c0:
    seq: []
  sym_info_t:
    seq:
      - type: sym_info_t_c0
        if: IsBigEndian()
  Elf32_Sym_fixed:
    seq: []
  Elf64_Sym_c0:
    seq: []
  Elf64_Sym:
    seq:
      - type: Elf64_Sym_c0
        if: sym_size and SectionHasData(sym_shndx)
  Elf32_Sym_c0:
    seq: []
  Elf32_Sym:
    seq:
      - type: Elf32_Sym_c0
        if: sym_size and SectionHasData(sym_shndx)
  anon_18_c0:
    seq: []
