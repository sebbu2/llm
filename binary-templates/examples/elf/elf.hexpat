#pragma description Decode the ELF format for both 32/64 bit in big/little
#pragma endian little

enum ei_class_2_e : u8 {
    ELFCLASSNONE = 0,
    ELFCLASS32 = 1,
    ELFCLASS64 = 2,
    ELFCLASSNUM = 3,
};

enum ei_data_e : u8 {
    ELFDATANONE = 0,
    ELFDATA2LSB = 1,
    ELFDATA2MSB = 2,
    ELFDATANUM = 3,
};

enum ei_version_e : u8 {
    E_NONE = 0,
    E_CURRENT = 1,
    E_NUM = 2,
};

enum ei_osabi_e : u8 {
    ELFOSABI_NONE = 0,
    ELFOSABI_HPUX = 1,
    ELFOSABI_NETBSD = 2,
    ELFOSABI_LINUX = 3,
    ELFOSABI_SOLARIS = 6,
    ELFOSABI_AIX = 7,
    ELFOSABI_IRIX = 8,
    ELFOSABI_FREEBSD = 9,
    ELFOSABI_TRU64 = 0xa,
    ELFOSABI_MODESTO = 0xb,
    ELFOSABI_OPENBSD = 0xc,
    ELFOSABI_OPENVMS = 0xd,
    ELFOSABI_NSK = 0xe,
    ELFOSABI_AROS = 0xf,
    ELFOSABI_ARM_AEABI = 0x40,
    ELFOSABI_ARM = 0x61,
    ELFOSABI_STANDALONE = 0xff,
};

enum e_machine32_e : u8 {
    EM_NONE = 0,
    EM_M32 = 1,
    EM_SPARC = 2,
    EM_386 = 3,
    EM_68K = 4,
    EM_88K = 5,
    reserved6 = 6,
    EM_860 = 7,
    EM_MIPS = 8,
    EM_S370 = 9,
    EM_MIPS_RS3_LE = 0xa,
    reserved11 = 0xb,
    reserved12 = 0xc,
    reserved13 = 0xd,
    reserved14 = 0xe,
    EM_PARISC = 0xf,
    reserved16 = 0x10,
    EM_VPP500 = 0x11,
    EM_SPARC32PLUS = 0x12,
    EM_960 = 0x13,
    EM_PPC = 0x14,
    EM_PPC64 = 0x15,
    EM_S390 = 0x16,
    reserved23 = 0x17,
    reserved24 = 0x18,
    reserved25 = 0x19,
    reserved26 = 0x1a,
    reserved27 = 0x1b,
    reserved28 = 0x1c,
    reserved29 = 0x1d,
    reserved30 = 0x1e,
    reserved31 = 0x1f,
    reserved32 = 0x20,
    reserved33 = 0x21,
    reserved34 = 0x22,
    reserved35 = 0x23,
    EM_V800 = 0x24,
    EM_FR20 = 0x25,
    EM_RH32 = 0x26,
    EM_RCE = 0x27,
    EM_ARM = 0x28,
    EM_ALPHA = 0x29,
    EM_SH = 0x2a,
    EM_SPARCV9 = 0x2b,
    EM_TRICORE = 0x2c,
    EM_ARC = 0x2d,
    EM_H8_300 = 0x2e,
    EM_H8_300H = 0x2f,
    EM_H8S = 0x30,
    EM_H8_500 = 0x31,
    EM_IA_64 = 0x32,
    EM_MIPS_X = 0x33,
    EM_COLDFIRE = 0x34,
    EM_68HC12 = 0x35,
    EM_MMA = 0x36,
    EM_PCP = 0x37,
    EM_NCPU = 0x38,
    EM_NDR1 = 0x39,
    EM_STARCORE = 0x3a,
    EM_ME16 = 0x3b,
    EM_ST100 = 0x3c,
    EM_TINYJ = 0x3d,
    EM_X86_64 = 0x3e,
    EM_PDSP = 0x3f,
    EM_PDP10 = 0x40,
    EM_PDP11 = 0x41,
    EM_FX66 = 0x42,
    EM_ST9PLUS = 0x43,
    EM_ST7 = 0x44,
    EM_68HC16 = 0x45,
    EM_68HC11 = 0x46,
    EM_68HC08 = 0x47,
    EM_68HC05 = 0x48,
    EM_SVX = 0x49,
    EM_ST19 = 0x4b,
    EM_CRIS = 0x4c,
    EM_JAVELIN = 0x4d,
    EM_FIREPATH = 0x4e,
    EM_ZSP = 0x4f,
    EM_MMIX = 0x50,
    EM_HUANY = 0x51,
    EM_PRISM = 0x52,
    EM_AVR = 0x53,
    EM_FR30 = 0x54,
    EM_D10V = 0x55,
    EM_D30V = 0x56,
    EM_V850 = 0x57,
    EM_M32R = 0x58,
    EM_MN10300 = 0x59,
    EM_MN10200 = 0x5a,
    EM_PJ = 0x5b,
    EM_OPENRISC = 0x5c,
    EM_ARC_A5 = 0x5d,
    EM_XTENSA = 0x5e,
    EM_VIDEOCORE = 0x5f,
    EM_TMM_GPP = 0x60,
    EM_NS32K = 0x61,
    EM_TPC = 0x62,
    EM_SNP1K = 0x63,
    EM_ST200 = 0x64,
    EM_IP2K = 0x65,
    EM_MAX = 0x66,
    EM_CR = 0x67,
    EM_F2MC16 = 0x68,
    EM_MSP430 = 0x69,
    EM_BLACKFIN = 0x6a,
    EM_SE_C33 = 0x6b,
    EM_SEP = 0x6c,
    EM_ARCA = 0x6d,
    EM_UNICORE = 0x6e,
};

enum e_version32_e : u8 {
    EV_NONE = 0,
    EV_CURRENT = 1,
};

enum p_type32_e : u8 {
    PT_NULL = 0,
    PT_LOAD = 1,
    PT_DYNAMIC = 2,
    PT_INTERP = 3,
    PT_NOTE = 4,
    PT_SHLIB = 5,
    PT_PHDR = 6,
    PT_TLS = 7,
    PT_NUM = 8,
    PT_LOOS = 0x60000000,
    PT_GNU_EH_FRAME = 0x6474e550,
    PT_GNU_STACK = 0x6474e551,
    PT_GNU_RELRO = 0x6474e552,
    PT_LOSUNW = 0x6ffffffa,
    PT_SUNWBSS = 0x6ffffffa,
    PT_SUNWSTACK = 0x6ffffffb,
    PT_HISUNW = 0x6fffffff,
    PT_HIOS = 0x6fffffff,
    PT_LOPROC = 0x70000000,
    PT_HIPROC = 0x7fffffff,
    PT_SHT_ARM_EXIDX = 0x70000001,
    PT_SHT_ARM_PREEMPTMAP = 0x70000002,
    PT_SHT_ARM_ATTRIBUTES = 0x70000003,
    PT_SHT_ARM_DEBUGOVERLAY = 0x70000004,
    PT_SHT_ARM_OVERLAYSECTION = 0x70000005,
};

enum p_flags32_e : u8 {
    PF_None = 0,
    PF_Exec = 1,
    PF_Write = 2,
    PF_Write_Exec = 3,
    PF_Read = 4,
    PF_Read_Exec = 5,
    PF_Read_Write = 6,
    PF_Read_Write_Exec = 7,
};

enum s_name32_e : u8 {
    SHN_UNDEF = 0,
    SHN_LORESERVE = 0xff00,
    SHN_LOPROC = 0xff00,
    SHN_BEFORE = 0xff00,
    SHN_AFTER = 0xff01,
    SHN_HIPROC = 0xff1f,
    SHN_LOOS = 0xff20,
    SHN_HIOS = 0xff3f,
    SHN_ABS = 0xfff1,
    SHN_COMMON = 0xfff2,
    SHN_XINDEX = 0xffff,
    SHN_HIRESERVE = 0xffff,
};

enum s_type32_e : u8 {
    SHT_NULL = 0,
    SHT_PROGBITS = 1,
    SHT_SYMTAB = 2,
    SHT_STRTAB = 3,
    SHT_RELA = 4,
    SHT_HASH = 5,
    SHT_DYNAMIC = 6,
    SHT_NOTE = 7,
    SHT_NOBITS = 8,
    SHT_REL = 9,
    SHT_SHLIB = 0xa,
    SHT_DYNSYM = 0xb,
    SHT_INIT_ARRAY = 0xe,
    SHT_FINI_ARRAY = 0xf,
    SHT_PREINIT_ARRAY = 0x10,
    SHT_GROUP = 0x11,
    SHT_SYMTAB_SHNDX = 0x12,
    SHT_NUM = 0x13,
    SHT_LOOS = 0x60000000,
    SHT_GNU_ATTRIBUTES = 0x6ffffff5,
    SHT_GNU_HASH = 0x6ffffff6,
    SHT_GNU_LIBLIST = 0x6ffffff7,
    SHT_CHECKSUM = 0x6ffffff8,
    SHT_LOSUNW = 0x6ffffffa,
    SHT_SUNW_move = 0x6ffffffa,
    SHT_SUNW_COMDAT = 0x6ffffffb,
    SHT_SUNW_syminfo = 0x6ffffffc,
    SHT_GNU_verdef = 0x6ffffffd,
    SHT_GNU_verdneed = 0x6ffffffe,
    SHT_GNY_versym = 0x6fffffff,
    SHT_HISUNW = 0x6fffffff,
    SHT_HIOS = 0x6fffffff,
    SHT_LOPROC = 0x70000000,
    SHT_HIPROC = 0x7fffffff,
    SHT_LOUSER = 0x80000000,
    SHT_HIUSER = 0x8fffffff,
};

struct e_ident_t {
    // x: e_ident_t_c0 carries no fields in the source schema
    // x: e_ident_t_c1 carries no fields in the source schema
};

struct section_table_entry32_t {
    // x: section_table_entry32_t_c0 carries no fields in the source schema
};

struct sym_info_t {
    // x: sym_info_t_c0 carries no fields in the source schema
};

struct Elf64_Sym {
    // x: Elf64_Sym_c0 carries no fields in the source schema
};

struct Elf32_Sym {
    // x: Elf32_Sym_c0 carries no fields in the source schema
};

s32 warnings;
string temp_warning;
s32 sec_tbl_elem[255];
string VAddr32;
string ReservedSectionName;
string DynamicType;
string ProgramType;
sht_flag_e KNOWN_SHF_FLAG_COUNT;
sht_flag_e KNOWN_SHF_FLAGS[KNOWN_SHF_FLAG_COUNT];
string SectionFlagName;
string SectionName;
string SectionName64;
string SymbolName;
string SymInfoEnums;
string SymbolName64;
s32 FindNamedSection;
u32 dt_symtab_offset;
u32 dt_symtab_entries;
u32 dt_strtab_offset;
