#pragma description Executable and Linkable Format
#pragma endian little

enum bits : u32 {
    1 = 0,  // 'b32'
    2 = 1,  // 'b64'
};

enum endian : u32 {
    1 = 0,  // 'le'
    2 = 1,  // 'be'
};

enum os_abi : u32 {
    0 = 0,  // 'system_v'
    1 = 1,  // 'hp_ux'
    2 = 2,  // 'netbsd'
    3 = 3,  // 'gnu'
    6 = 4,  // 'solaris'
    7 = 5,  // 'aix'
    8 = 6,  // 'irix'
    9 = 7,  // 'freebsd'
    10 = 8,  // 'tru64'
    11 = 9,  // 'modesto'
    12 = 10,  // 'openbsd'
    13 = 11,  // 'openvms'
    14 = 12,  // 'nsk'
    15 = 13,  // 'aros'
    16 = 14,  // 'fenixos'
    17 = 15,  // 'cloudabi'
    18 = 16,  // 'openvos'
    51 = 17,  // 'cuda'
    64 = 18,  // 'arm_aeabi'
    65 = 19,  // 'arm_fdpic'
    66 = 20,  // 'amdgpu_mesa3d'
    97 = 21,  // 'arm'
    255 = 22,  // 'standalone'
};

enum obj_type : u32 {
    0 = 0,  // 'no_file_type'
    1 = 1,  // 'relocatable'
    2 = 2,  // 'executable'
    3 = 3,  // 'shared'
    4 = 4,  // 'core'
};

enum machine : u32 {
    0 = 0,  // 'no_machine'
    1 = 1,  // 'm32'
    2 = 2,  // 'sparc'
    3 = 3,  // 'i386'
    4 = 4,  // 'm68k'
    5 = 5,  // 'm88k'
    6 = 6,  // 'iamcu'
    7 = 7,  // 'i860'
    8 = 8,  // 'mips'
    9 = 9,  // 's370'
    10 = 10,  // 'mips_rs3_le'
    11 = 11,  // 'old_sparc_v9'
    15 = 12,  // 'parisc'
    17 = 13,  // 'vpp500'
    18 = 14,  // 'sparc32plus'
    19 = 15,  // 'i960'
    20 = 16,  // 'powerpc'
    21 = 17,  // 'powerpc64'
    22 = 18,  // 's390'
    23 = 19,  // 'spu'
    36 = 20,  // 'v800'
    37 = 21,  // 'fr20'
    38 = 22,  // 'rh32'
    39 = 23,  // 'mcore'
    40 = 24,  // 'arm'
    41 = 25,  // 'old_alpha'
    42 = 26,  // 'superh'
    43 = 27,  // 'sparc_v9'
    44 = 28,  // 'tricore'
    45 = 29,  // 'arc'
    46 = 30,  // 'h8_300'
    47 = 31,  // 'h8_300h'
    48 = 32,  // 'h8s'
    49 = 33,  // 'h8_500'
    50 = 34,  // 'ia_64'
    51 = 35,  // 'mips_x'
    52 = 36,  // 'coldfire'
    53 = 37,  // 'm68hc12'
    54 = 38,  // 'mma'
    55 = 39,  // 'pcp'
    56 = 40,  // 'ncpu'
    57 = 41,  // 'ndr1'
    58 = 42,  // 'starcore'
    59 = 43,  // 'me16'
    60 = 44,  // 'st100'
    61 = 45,  // 'tinyj'
    62 = 46,  // 'x86_64'
    63 = 47,  // 'pdsp'
    64 = 48,  // 'pdp10'
    65 = 49,  // 'pdp11'
    66 = 50,  // 'fx66'
    67 = 51,  // 'st9plus'
    68 = 52,  // 'st7'
    69 = 53,  // 'm68hc16'
    70 = 54,  // 'm68hc11'
    71 = 55,  // 'm68hc08'
    72 = 56,  // 'm68hc05'
    73 = 57,  // 'svx'
    74 = 58,  // 'st19'
    75 = 59,  // 'vax'
    76 = 60,  // 'cris'
    77 = 61,  // 'javelin'
    78 = 62,  // 'firepath'
    79 = 63,  // 'zsp'
    80 = 64,  // 'mmix'
    81 = 65,  // 'huany'
    82 = 66,  // 'prism'
    83 = 67,  // 'avr'
    84 = 68,  // 'fr30'
    85 = 69,  // 'd10v'
    86 = 70,  // 'd30v'
    87 = 71,  // 'v850'
    88 = 72,  // 'm32r'
    89 = 73,  // 'mn10300'
    90 = 74,  // 'mn10200'
    91 = 75,  // 'picojava'
    92 = 76,  // 'or1k'
    93 = 77,  // 'arc_compact'
    94 = 78,  // 'xtensa'
    95 = 79,  // 'videocore'
    96 = 80,  // 'tmm_gpp'
    97 = 81,  // 'ns32k'
    98 = 82,  // 'tpc'
    99 = 83,  // 'snp1k'
    100 = 84,  // 'st200'
    101 = 85,  // 'ip2k'
    102 = 86,  // 'max'
    103 = 87,  // 'cr'
    104 = 88,  // 'f2mc16'
    105 = 89,  // 'msp430'
    106 = 90,  // 'blackfin'
    107 = 91,  // 'se_c33'
    108 = 92,  // 'sep'
    109 = 93,  // 'arca'
    110 = 94,  // 'unicore'
    111 = 95,  // 'excess'
    112 = 96,  // 'dxp'
    113 = 97,  // 'altera_nios2'
    114 = 98,  // 'crx'
    115 = 99,  // 'xgate'
    116 = 100,  // 'c166'
    117 = 101,  // 'm16c'
    118 = 102,  // 'dspic30f'
    119 = 103,  // 'freescale_ce'
    120 = 104,  // 'm32c'
    131 = 105,  // 'tsk3000'
    132 = 106,  // 'rs08'
    133 = 107,  // 'sharc'
    134 = 108,  // 'ecog2'
    135 = 109,  // 'score7'
    136 = 110,  // 'dsp24'
    137 = 111,  // 'videocore3'
    138 = 112,  // 'latticemico32'
    139 = 113,  // 'se_c17'
    140 = 114,  // 'ti_c6000'
    141 = 115,  // 'ti_c2000'
    142 = 116,  // 'ti_c5500'
    143 = 117,  // 'ti_arp32'
    144 = 118,  // 'ti_pru'
    160 = 119,  // 'mmdsp_plus'
    161 = 120,  // 'cypress_m8c'
    162 = 121,  // 'r32c'
    163 = 122,  // 'trimedia'
    164 = 123,  // 'qdsp6'
    165 = 124,  // 'i8051'
    166 = 125,  // 'stxp7x'
    167 = 126,  // 'nds32'
    168 = 127,  // 'ecog1x'
    169 = 128,  // 'maxq30'
    170 = 129,  // 'ximo16'
    171 = 130,  // 'manik'
    172 = 131,  // 'cray_nv2'
    173 = 132,  // 'rx'
    174 = 133,  // 'metag'
    175 = 134,  // 'mcst_elbrus'
    176 = 135,  // 'ecog16'
    177 = 136,  // 'cr16'
    178 = 137,  // 'etpu'
    179 = 138,  // 'sle9x'
    180 = 139,  // 'l1om'
    181 = 140,  // 'k1om'
    182 = 141,  // 'intel182'
    183 = 142,  // 'aarch64'
    184 = 143,  // 'arm184'
    185 = 144,  // 'avr32'
    186 = 145,  // 'stm8'
    187 = 146,  // 'tile64'
    188 = 147,  // 'tilepro'
    189 = 148,  // 'microblaze'
    190 = 149,  // 'cuda'
    191 = 150,  // 'tilegx'
    192 = 151,  // 'cloudshield'
    193 = 152,  // 'corea_1st'
    194 = 153,  // 'corea_2nd'
    195 = 154,  // 'arc_compact2'
    196 = 155,  // 'open8'
    197 = 156,  // 'rl78'
    198 = 157,  // 'videocore5'
    199 = 158,  // 'renesas_78k0r'
    200 = 159,  // 'freescale_56800ex'
    201 = 160,  // 'ba1'
    202 = 161,  // 'ba2'
    203 = 162,  // 'xcore'
    204 = 163,  // 'mchp_pic'
    205 = 164,  // 'intelgt'
    206 = 165,  // 'intel206'
    207 = 166,  // 'intel207'
    208 = 167,  // 'intel208'
    209 = 168,  // 'intel209'
    210 = 169,  // 'km32'
    211 = 170,  // 'kmx32'
    212 = 171,  // 'kmx16'
    213 = 172,  // 'kmx8'
    214 = 173,  // 'kvarc'
    215 = 174,  // 'cdp'
    216 = 175,  // 'coge'
    217 = 176,  // 'cool'
    218 = 177,  // 'norc'
    219 = 178,  // 'csr_kalimba'
    220 = 179,  // 'z80'
    221 = 180,  // 'visium'
    222 = 181,  // 'ft32'
    223 = 182,  // 'moxie'
    224 = 183,  // 'amdgpu'
    243 = 184,  // 'riscv'
    244 = 185,  // 'lanai'
    245 = 186,  // 'ceva'
    246 = 187,  // 'ceva_x2'
    247 = 188,  // 'bpf'
    248 = 189,  // 'graphcore_ipu'
    249 = 190,  // 'img1'
    250 = 191,  // 'nfp'
    251 = 192,  // 've'
    252 = 193,  // 'csky'
    253 = 194,  // 'arc_compact3_64'
    254 = 195,  // 'mcs6502'
    255 = 196,  // 'arc_compact3'
    256 = 197,  // 'kvx'
    257 = 198,  // 'wdc_65816'
    258 = 199,  // 'loongarch'
    259 = 200,  // 'kf32'
    260 = 201,  // 'u16_u8core'
    261 = 202,  // 'tachyum'
    262 = 203,  // 'nxp_56800ef'
    263 = 204,  // 'sbf'
    264 = 205,  // 'ai_engine'
    265 = 206,  // 'sima_mla'
    266 = 207,  // 'bang'
    267 = 208,  // 'loonggpu'
    268 = 209,  // 'sw64'
    269 = 210,  // 'ai_engine_ctrlcode'
    270 = 211,  // 'ppu'
    4183 = 212,  // 'avr_old'
    4185 = 213,  // 'msp430_old'
    4643 = 214,  // 'adapteva_epiphany'
    9520 = 215,  // 'mt'
    13104 = 216,  // 'cygnus_fr30'
    16727 = 217,  // 'webassembly'
    18056 = 218,  // 'xc16x'
    19951 = 219,  // 's12z'
    21569 = 220,  // 'cygnus_frv'
    23205 = 221,  // 'dlx'
    30288 = 222,  // 'cygnus_d10v'
    30326 = 223,  // 'cygnus_d30v'
    33303 = 224,  // 'ip2k_old'
    36901 = 225,  // 'cygnus_powerpc'
    36902 = 226,  // 'alpha'
    36929 = 227,  // 'cygnus_m32r'
    36992 = 228,  // 'cygnus_v850'
    41872 = 229,  // 's390_old'
    43975 = 230,  // 'xtensa_old'
    44357 = 231,  // 'xstormy16'
    47787 = 232,  // 'microblaze_old'
    48879 = 233,  // 'cygnus_mn10300'
    57005 = 234,  // 'cygnus_mn10200'
    65200 = 235,  // 'm32c_old'
    65210 = 236,  // 'iq2000'
    65211 = 237,  // 'nios32'
    61453 = 238,  // 'cygnus_mep'
    65261 = 239,  // 'moxie_old'
};

enum ph_type : u32 {
    0 = 0,  // 'null_type'
    1 = 1,  // 'load'
    2 = 2,  // 'dynamic'
    3 = 3,  // 'interp'
    4 = 4,  // 'note'
    5 = 5,  // 'shlib'
    6 = 6,  // 'phdr'
    7 = 7,  // 'tls'
    1684333904 = 8,  // 'sunw_unwind'
    1685382480 = 9,  // 'gnu_eh_frame'
    1685382481 = 10,  // 'gnu_stack'
    1685382482 = 11,  // 'gnu_relro'
    1685382483 = 12,  // 'gnu_property'
    1685382484 = 13,  // 'gnu_sframe'
    1694766464 = 14,  // 'pax_flags'
    1705237477 = 15,  // 'openbsd_mutable'
    1705237478 = 16,  // 'openbsd_randomize'
    1705237479 = 17,  // 'openbsd_wxneeded'
    1705237480 = 18,  // 'openbsd_nobtcfi'
    1705237481 = 19,  // 'openbsd_syscalls'
    1705253862 = 20,  // 'openbsd_bootdata'
    1879048183 = 21,  // 'sunw_sysstat_zone'
    1879048184 = 22,  // 'sunw_sysstat'
    1879048185 = 23,  // 'sunw_reserve'
    1879048186 = 24,  // 'sunw_bss'
    1879048187 = 25,  // 'sunw_stack'
    1879048188 = 26,  // 'sunw_dtrace'
    1879048189 = 27,  // 'sunw_cap'
    1879048192 = 28,  // 'arm_archext'
    1879048193 = 29,  // 'arm_exidx'
    1879048194 = 30,  // 'aarch64_memtag_mte'
    1879048195 = 31,  // 'riscv_attributes'
};

enum sh_type : u32 {
    0 = 0,  // 'null_type'
    1 = 1,  // 'progbits'
    2 = 2,  // 'symtab'
    3 = 3,  // 'strtab'
    4 = 4,  // 'rela'
    5 = 5,  // 'hash'
    6 = 6,  // 'dynamic'
    7 = 7,  // 'note'
    8 = 8,  // 'nobits'
    9 = 9,  // 'rel'
    10 = 10,  // 'shlib'
    11 = 11,  // 'dynsym'
    14 = 12,  // 'init_array'
    15 = 13,  // 'fini_array'
    16 = 14,  // 'preinit_array'
    17 = 15,  // 'group'
    18 = 16,  // 'symtab_shndx'
    19 = 17,  // 'relr'
    1610612737 = 18,  // 'android_rel'
    1610612738 = 19,  // 'android_rela'
    1879000832 = 20,  // 'gnu_incremental_inputs'
    1879002112 = 21,  // 'llvm_odrtab'
    1879002113 = 22,  // 'llvm_linker_options'
    1879002115 = 23,  // 'llvm_addrsig'
    1879002116 = 24,  // 'llvm_dependent_libraries'
    1879002117 = 25,  // 'llvm_sympart'
    1879002118 = 26,  // 'llvm_part_ehdr'
    1879002119 = 27,  // 'llvm_part_phdr'
    1879002120 = 28,  // 'llvm_bb_addr_map_v0'
    1879002121 = 29,  // 'llvm_call_graph_profile'
    1879002122 = 30,  // 'llvm_bb_addr_map'
    1879002123 = 31,  // 'llvm_offloading'
    1879002124 = 32,  // 'llvm_lto'
    1879002125 = 33,  // 'llvm_jt_sizes'
    1879002126 = 34,  // 'llvm_cfi_jump_table'
    1879002127 = 35,  // 'llvm_call_graph'
    1879002128 = 36,  // 'llvm_dyndbg_elf'
    1879047936 = 37,  // 'android_relr'
    1879048171 = 38,  // 'sunw_ctf'
    1879048172 = 39,  // 'sunw_symnsort'
    1879048173 = 40,  // 'sunw_phname'
    1879048174 = 41,  // 'sunw_ancillary'
    1879048175 = 42,  // 'sunw_capchain'
    1879048176 = 43,  // 'sunw_capinfo'
    1879048177 = 44,  // 'sunw_symsort'
    1879048178 = 45,  // 'sunw_tlssort'
    1879048179 = 46,  // 'sunw_ldynsym'
    1879048180 = 47,  // 'gnu_sframe'
    1879048181 = 48,  // 'gnu_attributes'
    1879048182 = 49,  // 'gnu_hash'
    1879048183 = 50,  // 'gnu_liblist'
    1879048184 = 51,  // 'checksum'
    1879048185 = 52,  // 'gnu_object_only'
    1879048186 = 53,  // 'sunw_move'
    1879048187 = 54,  // 'sunw_comdat'
    1879048188 = 55,  // 'sunw_syminfo'
    1879048189 = 56,  // 'gnu_verdef'
    1879048190 = 57,  // 'gnu_verneed'
    1879048191 = 58,  // 'gnu_versym'
    1879048192 = 59,  // 'sparc_gotdata'
    1879048193 = 60,  // 'x86_64_unwind'
    1879048194 = 61,  // 'arm_preemptmap'
    1879048195 = 62,  // 'arm_attributes'
    1879048196 = 63,  // 'arm_debugoverlay'
    1879048197 = 64,  // 'arm_overlaysection'
    1879048199 = 65,  // 'aarch64_memtag_globals_static'
    1879048200 = 66,  // 'aarch64_memtag_globals_dynamic'
};

enum version_index_special : u32 {
    0 = 0,  // 'local'
    1 = 1,  // 'global_symbol'
    65281 = 2,  // 'eliminate'
};

enum symbol_visibility : u32 {
    0 = 0,  // 'default'
    1 = 1,  // 'internal'
    2 = 2,  // 'hidden'
    3 = 3,  // 'protected'
    4 = 4,  // 'exported'
    5 = 5,  // 'singleton'
    6 = 6,  // 'eliminate'
};

enum symbol_binding : u32 {
    0 = 0,  // 'local'
    1 = 1,  // 'global_symbol'
    2 = 2,  // 'weak'
    10 = 3,  // 'os10'
    11 = 4,  // 'os11'
    12 = 5,  // 'os12'
    13 = 6,  // 'proc13'
    14 = 7,  // 'proc14'
    15 = 8,  // 'proc15'
};

enum symbol_type : u32 {
    0 = 0,  // 'no_type'
    1 = 1,  // 'object'
    2 = 2,  // 'func'
    3 = 3,  // 'section'
    4 = 4,  // 'file'
    5 = 5,  // 'common'
    6 = 6,  // 'tls'
    8 = 7,  // 'relc'
    9 = 8,  // 'srelc'
    10 = 9,  // 'gnu_ifunc'
    11 = 10,  // 'os11'
    12 = 11,  // 'os12'
    13 = 12,  // 'proc13'
    14 = 13,  // 'proc14'
    15 = 14,  // 'proc15'
};

enum section_header_idx_special : u32 {
    0 = 0,  // 'undefined'
    65280 = 1,  // 'before'
    65281 = 2,  // 'after'
    65282 = 3,  // 'amd64_lcommon'
    65343 = 4,  // 'sunw_ignore'
    65521 = 5,  // 'abs'
    65522 = 6,  // 'common'
    65535 = 7,  // 'xindex'
};

enum dynamic_array_tags : u32 {
    0 = 0,  // 'null'
    1 = 1,  // 'needed'
    2 = 2,  // 'pltrelsz'
    3 = 3,  // 'pltgot'
    4 = 4,  // 'hash'
    5 = 5,  // 'strtab'
    6 = 6,  // 'symtab'
    7 = 7,  // 'rela'
    8 = 8,  // 'relasz'
    9 = 9,  // 'relaent'
    10 = 10,  // 'strsz'
    11 = 11,  // 'syment'
    12 = 12,  // 'init'
    13 = 13,  // 'fini'
    14 = 14,  // 'soname'
    15 = 15,  // 'rpath'
    16 = 16,  // 'symbolic'
    17 = 17,  // 'rel'
    18 = 18,  // 'relsz'
    19 = 19,  // 'relent'
    20 = 20,  // 'pltrel'
    21 = 21,  // 'debug'
    22 = 22,  // 'textrel'
    23 = 23,  // 'jmprel'
    24 = 24,  // 'bind_now'
    25 = 25,  // 'init_array'
    26 = 26,  // 'fini_array'
    27 = 27,  // 'init_arraysz'
    28 = 28,  // 'fini_arraysz'
    29 = 29,  // 'runpath'
    30 = 30,  // 'flags'
    32 = 31,  // 'preinit_array'
    33 = 32,  // 'preinit_arraysz'
    34 = 33,  // 'symtab_shndx'
    35 = 34,  // 'relrsz'
    36 = 35,  // 'relr'
    37 = 36,  // 'relrent'
    1610612749 = 37,  // 'sunw_auxiliary'
    1610612750 = 38,  // 'sunw_rtldinf'
    1610612751 = 39,  // 'sunw_filter'
    1610612752 = 40,  // 'sunw_cap'
    1610612753 = 41,  // 'sunw_symtab'
    1610612754 = 42,  // 'sunw_symsz'
    1610612755 = 43,  // 'sunw_sortent'
    1610612756 = 44,  // 'sunw_symsort'
    1610612757 = 45,  // 'sunw_symsortsz'
    1610612758 = 46,  // 'sunw_tlssort'
    1610612759 = 47,  // 'sunw_tlssortsz'
    1610612760 = 48,  // 'sunw_capinfo'
    1610612761 = 49,  // 'sunw_strpad'
    1610612762 = 50,  // 'sunw_capchain'
    1610612763 = 51,  // 'sunw_ldmach'
    1610612764 = 52,  // 'sunw_symtab_shndx'
    1610612765 = 53,  // 'sunw_capchainent'
    1610612766 = 54,  // 'sunw_deferred'
    1610612767 = 55,  // 'sunw_capchainsz'
    1610612768 = 56,  // 'sunw_phname'
    1610612769 = 57,  // 'sunw_parent'
    1610612771 = 58,  // 'sunw_sx_aslr'
    1610612773 = 59,  // 'sunw_relax'
    1610612775 = 60,  // 'sunw_kmod'
    1610612777 = 61,  // 'sunw_sx_nxheap'
    1610612779 = 62,  // 'sunw_sx_nxstack'
    1610612781 = 63,  // 'sunw_sx_adiheap'
    1610612783 = 64,  // 'sunw_sx_adistack'
    1610612785 = 65,  // 'sunw_sx_ssbd'
    1610612786 = 66,  // 'sunw_symnsort'
    1610612787 = 67,  // 'sunw_symnsortsz'
    1879047668 = 68,  // 'gnu_flags_1'
    1879047669 = 69,  // 'gnu_prelinked'
    1879047670 = 70,  // 'gnu_conflictsz'
    1879047671 = 71,  // 'gnu_liblistsz'
    1879047672 = 72,  // 'checksum'
    1879047673 = 73,  // 'pltpadsz'
    1879047674 = 74,  // 'moveent'
    1879047675 = 75,  // 'movesz'
    1879047676 = 76,  // 'feature_1'
    1879047677 = 77,  // 'posflag_1'
    1879047678 = 78,  // 'syminsz'
    1879047679 = 79,  // 'syminent'
    1879047925 = 80,  // 'gnu_hash'
    1879047926 = 81,  // 'tlsdesc_plt'
    1879047927 = 82,  // 'tlsdesc_got'
    1879047928 = 83,  // 'gnu_conflict'
    1879047929 = 84,  // 'gnu_liblist'
    1879047930 = 85,  // 'config'
    1879047931 = 86,  // 'depaudit'
    1879047932 = 87,  // 'audit'
    1879047933 = 88,  // 'pltpad'
    1879047934 = 89,  // 'movetab'
    1879047935 = 90,  // 'syminfo'
    1879048176 = 91,  // 'versym'
    1879048185 = 92,  // 'relacount'
    1879048186 = 93,  // 'relcount'
    1879048187 = 94,  // 'flags_1'
    1879048188 = 95,  // 'verdef'
    1879048189 = 96,  // 'verdefnum'
    1879048190 = 97,  // 'verneed'
    1879048191 = 98,  // 'verneednum'
    1879048193 = 99,  // 'sparc_register'
    117440513 = 100,  // 'deprecated_sparc_register'
    2147483645 = 101,  // 'auxiliary'
    2147483646 = 102,  // 'used'
    2147483647 = 103,  // 'filter'
};

struct phdr_type_flags {
    u8 read[0];
    u8 write[0];
    u8 execute[0];
    u8 mask_proc[0];
};

struct section_header_flags {
    u8 write[0];
    u8 alloc[0];
    u8 exec_instr[0];
    u8 merge[0];
    u8 strings[0];
    u8 info_link[0];
    u8 link_order[0];
    u8 os_nonconforming[0];
    u8 group[0];
    u8 tls[0];
    u8 compressed[0];
    u8 mask_os[0];
    u8 retain[0];
    u8 gnu_mbind[0];
    u8 mask_proc[0];
    u8 ordered[0];
    u8 exclude[0];
};

struct dt_flag_values {
    u8 origin[0];
    u8 symbolic[0];
    u8 textrel[0];
    u8 bind_now[0];
    u8 static_tls[0];
};

struct dt_flag_1_values {
    u8 now[0];
    u8 rtld_global[0];
    u8 group[0];
    u8 no_delete[0];
    u8 load_fltr[0];
    u8 init_first[0];
    u8 no_open[0];
    u8 origin[0];
    u8 direct[0];
    u8 trans[0];
    u8 interpose[0];
    u8 no_def_lib[0];
    u8 no_dump[0];
    u8 conf_alt[0];
    u8 end_filtee[0];
    u8 disp_rel_dne[0];
    u8 disp_rel_pnd[0];
    u8 no_direct[0];
    u8 ign_mul_def[0];
    u8 no_ksyms[0];
    u8 no_hdr[0];
    u8 edited[0];
    u8 no_reloc[0];
    u8 sym_intpose[0];
    u8 glob_audit[0];
    u8 singleton[0];
    u8 stub[0];
    u8 pie[0];
    u8 kmod[0];
    u8 weak_filter[0];
    u8 no_common[0];
};

struct endian_elf {
    u16 e_type;
    u16 machine;
    u32 e_version;
    if (root.bits == "bits::b32") {
        u32 entry_point;
    }
    if (root.bits == "bits::b64") {
        u64 entry_point;
    }
    if (root.bits == "bits::b32") {
        u32 ofs_program_headers;
    }
    if (root.bits == "bits::b64") {
        u64 ofs_program_headers;
    }
    if (root.bits == "bits::b32") {
        u32 ofs_section_headers;
    }
    if (root.bits == "bits::b64") {
        u64 ofs_section_headers;
    }
    u8 flags[4];
    u16 e_ehsize;
    u16 program_header_size;
    u16 num_program_headers;
    u16 section_header_size;
    u16 num_section_headers;
    u16 section_names_idx;
    program_header program_headers @ ofs_program_headers;
    section_header section_headers @ ofs_section_headers;
    strings_struct section_names @ section_headers[section_names_idx].ofs_body;
};

u8 magic[4] [[comment("File identification, must be 0x7f + \"ELF\".")]];
u8 bits [[comment("File class: designates target machine word size (32 or 64\nbits). The size of many integer fields in this format will\ndepend on this setting.")]];
u8 endian [[comment("Endianness used for all integers.")]];
u8 ei_version [[comment("ELF header version.")]];
u8 abi [[comment("Specifies which OS- and ABI-related extensions will be used\nin this ELF file.")]];
u8 abi_version [[comment("Version of ABI targeted by this ELF file. Interpretation\ndepends on `abi` attribute.")]];
u8 pad[0];
endian_elf header;
u8 sh_idx_lo_reserved[0];
u8 sh_idx_lo_proc[0];
u8 sh_idx_hi_proc[0];
u8 sh_idx_lo_os[0];
u8 sh_idx_hi_os[0];
u8 sh_idx_hi_reserved[0];
