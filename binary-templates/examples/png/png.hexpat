#pragma description PNG (Portable Network Graphics) file
#pragma endian big

enum color_type : u32 {
    0 = 0,  // 'greyscale'
    2 = 1,  // 'truecolor'
    3 = 2,  // 'indexed'
    4 = 3,  // 'greyscale_alpha'
    6 = 4,  // 'truecolor_alpha'
};

enum phys_unit : u32 {
    0 = 0,  // 'unknown'
    1 = 1,  // 'meter'
};

enum compression_methods : u32 {
    0 = 0,  // 'zlib'
};

enum dispose_op_values : u32 {
    0 = 0,  // 'none'
    1 = 1,  // 'background'
    2 = 2,  // 'previous'
};

enum blend_op_values : u32 {
    0 = 0,  // 'source'
    1 = 1,  // 'over'
};

enum filter_method : u32 {
    0 = 0,  // 'base'
};

enum interlace_method : u32 {
    0 = 0,  // 'none'
    1 = 1,  // 'adam7'
};

struct chunk {
    u32 len;
    u8 type_raw[4] [[comment("Each byte of a chunk type is restricted to the hexadecimal values\n0x41..0x5a and 0x61..0x7a, i.e. uppercase and lowercase ASCII letters\n(`A-Z` and `a-z`).")]];
    if (type == "PLTE") {
        plte_chunk body;
    }
    if (type == "cHRM") {
        chrm_chunk body;
    }
    if (type == "cICP") {
        cicp_chunk body;
    }
    if (type == "cLLI") {
        clli_chunk body;
    }
    if (type == "gAMA") {
        gama_chunk body;
    }
    if (type == "iCCP") {
        iccp_chunk body;
    }
    if (type == "mDCV") {
        mdcv_chunk body;
    }
    if (type == "sBIT") {
        sbit_chunk body;
    }
    if (type == "sRGB") {
        srgb_chunk body;
    }
    if (type == "bKGD") {
        bkgd_chunk body;
    }
    if (type == "hIST") {
        hist_chunk body;
    }
    if (type == "tRNS") {
        trns_chunk body;
    }
    if (type == "pHYs") {
        phys_chunk body;
    }
    if (type == "sPLT") {
        splt_chunk body;
    }
    if (type == "eXIf") {
        exif_chunk body;
    }
    if (type == "tIME") {
        time_chunk body;
    }
    if (type == "iTXt") {
        international_text_chunk body;
    }
    if (type == "tEXt") {
        text_chunk body;
    }
    if (type == "zTXt") {
        compressed_text_chunk body;
    }
    if (type == "acTL") {
        animation_control_chunk body;
    }
    if (type == "fcTL") {
        frame_control_chunk body;
    }
    if (type == "fdAT") {
        frame_data_chunk body;
    }
    if (type == "mkBS") {
        adobe_fireworks_chunk body;
    }
    if (type == "mkTS") {
        adobe_fireworks_chunk body;
    }
    if (type == "prVW") {
        adobe_fireworks_chunk body;
    }
    if (type == "skMf") {
        evernote_skmf_chunk body;
    }
    if (type == "skRf") {
        evernote_skrf_chunk body;
    }
    if (type == "atCh") {
        atch_chunk body;
    }
    if (type != "PLTE" and type != "cHRM" and type != "cICP" and type != "cLLI" and type != "gAMA" and type != "iCCP" and type != "mDCV" and type != "sBIT" and type != "sRGB" and type != "bKGD" and type != "hIST" and type != "tRNS" and type != "pHYs" and type != "sPLT" and type != "eXIf" and type != "tIME" and type != "iTXt" and type != "tEXt" and type != "zTXt" and type != "acTL" and type != "fcTL" and type != "fdAT" and type != "mkBS" and type != "mkTS" and type != "prVW" and type != "skMf" and type != "skRf" and type != "atCh") {
        u8 _body_rest[len];
    }
    u32 crc;
    u8 type[0];
    u8 is_ancillary[0];
    u8 is_private[0];
    u8 reserved_bit[0];
    u8 is_safe_to_copy[0];
};

struct ihdr_chunk {
    u32 width;
    u32 height;
    u8 bit_depth;
    u8 color_type;
    u8 compression_method;
    u8 filter_method;
    u8 interlace_method;
};

struct plte_chunk {
    rgb entries[while(std::mem::tell() < std::mem::size())];
};

struct rgb {
    u8 r;
    u8 g;
    u8 b;
};

struct cicp_chunk {
    u8 color_primaries [[comment("values above 22 are reserved, see\n<https://github.com/pnggroup/pngcheck/blob/bd33ad6490269df07cac81e5305f4ebf56c2b637/pngcheck.c#L3322-L3325>")]];
    u8 transfer_function [[comment("values above 18 are reserved, see\n<https://github.com/pnggroup/pngcheck/blob/bd33ad6490269df07cac81e5305f4ebf56c2b637/pngcheck.c#L3326-L3329>")]];
    u8 matrix_coefficients [[comment("From the [official\nspecification](https://www.w3.org/TR/2025/REC-png-3-20250624/#cICP-chunk):\n\n> RGB is currently the only supported color model in PNG, and as such\n> `Matrix Coefficients` shall be se")]];
    u8 video_full_range_flag [[comment("From the [official\nspecification](https://www.w3.org/TR/2025/REC-png-3-20250624/#cICP-chunk):\n\n> If `Video Full Range Flag` value is `1`, then the image is a\n> full-range image. Typically, images in t")]];
};

struct clli_chunk {
    u32 max_content_light_level_int;
    u32 max_frame_average_light_level_int;
    u8 max_content_light_level[0];
    u8 max_frame_average_light_level[0];
};

struct chrm_chunk {
    chrm_chromaticity white_point;
    chrm_chromaticity red;
    chrm_chromaticity green;
    chrm_chromaticity blue;
};

struct chrm_chromaticity {
    u32 x_int;
    u32 y_int;
    u8 x[0];
    u8 y[0];
};

struct gama_chunk {
    u32 gamma_int [[comment("Image gamma multiplied by 100000 (a gamma value of 1/2.2 is stored as\n45455)")]];
    u8 gamma[0];
    u8 inv_gamma[0];
};

struct iccp_chunk {
    strz profile_name [[comment("Any convenient name for referring to the profile. It is\ncase-sensitive.\n\nProfile names must contain only printable ISO-8859-1 (Latin-1)\ncharacters and spaces; that is, only code points 0x20-0x7E and\n0")]];
    u8 compression_method;
    icc_4 profile [[comment("Embedded ICC profile.\n\nThe color space of the ICC profile must be:\n\n* an RGB color space for color images (color types\n  `color_type::truecolor` = 2, `color_type::indexed` = 3, and\n  `color_type::true")]];
};

struct mdcv_chunk {
    mdcv_chromaticity red;
    mdcv_chromaticity green;
    mdcv_chromaticity blue;
    mdcv_chromaticity white_point;
    u32 max_luminance_int;
    u32 min_luminance_int;
    u8 max_luminance[0];
    u8 min_luminance[0];
};

struct mdcv_chromaticity {
    u16 x_int;
    u16 y_int;
    u8 x[0];
    u8 y[0];
};

struct sbit_chunk {
    if (root.ihdr.color_type == "color_type::greyscale") {
        sbit_greyscale(false) significant_bits;
    }
    if (root.ihdr.color_type == "color_type::truecolor") {
        sbit_truecolor(false) significant_bits;
    }
    if (root.ihdr.color_type == "color_type::indexed") {
        sbit_truecolor(false) significant_bits;
    }
    if (root.ihdr.color_type == "color_type::greyscale_alpha") {
        sbit_greyscale(true) significant_bits;
    }
    if (root.ihdr.color_type == "color_type::truecolor_alpha") {
        sbit_truecolor(true) significant_bits;
    }
    u8 sample_depth[0];
};

struct sbit_greyscale {
    u8 grey;
    if (has_alpha) u8 alpha;
};

struct sbit_truecolor {
    u8 red;
    u8 green;
    u8 blue;
    if (has_alpha) u8 alpha;
};

struct srgb_chunk {
    u8 render_intent;
};

struct bkgd_chunk {
    if (root.ihdr.color_type == "color_type::greyscale") {
        bkgd_greyscale bkgd;
    }
    if (root.ihdr.color_type == "color_type::greyscale_alpha") {
        bkgd_greyscale bkgd;
    }
    if (root.ihdr.color_type == "color_type::truecolor") {
        bkgd_truecolor bkgd;
    }
    if (root.ihdr.color_type == "color_type::truecolor_alpha") {
        bkgd_truecolor bkgd;
    }
    if (root.ihdr.color_type == "color_type::indexed") {
        bkgd_indexed bkgd;
    }
};

struct bkgd_greyscale {
    u16 value;
};

struct bkgd_truecolor {
    u16 red;
    u16 green;
    u16 blue;
};

struct bkgd_indexed {
    u8 palette_index;
};

struct hist_chunk {
    u16 usage_freqs[while(std::mem::tell() < std::mem::size())] [[comment("Usage frequencies of each color in the palette.\n\nThere must be exactly one entry for each entry in the `PLTE` chunk. Each\nentry is proportional to the fraction of pixels in the image that have\nthat pa")]];
};

struct trns_chunk {
    if (root.ihdr.color_type == color_type.indexed) u8 palette_alphas[while(std::mem::tell() < std::mem::size())] [[comment("Alpha values associated with palette entries in the `PLTE` chunk.\n\nEach entry indicates that pixels of the corresponding palette index\nshall be treated as having the specified alpha value. Alpha value")]];
    if (root.ihdr.color_type == "color_type::greyscale") {
        trns_greyscale_color transparent_color [[comment("Pixels of the specified grey sample value or RGB sample values are\ntreated as transparent (equivalent to alpha value 0); all other pixels\nare to be treated as fully opaque (alpha value `2^{bitdepth} -")]];
    }
    if (root.ihdr.color_type == "color_type::truecolor") {
        trns_truecolor_color transparent_color [[comment("Pixels of the specified grey sample value or RGB sample values are\ntreated as transparent (equivalent to alpha value 0); all other pixels\nare to be treated as fully opaque (alpha value `2^{bitdepth} -")]];
    }
    u8 sample_mask[0];
};

struct trns_greyscale_color {
    u16 grey_raw;
    u8 grey[0];
};

struct trns_truecolor_color {
    u16 red_raw;
    u16 green_raw;
    u16 blue_raw;
    u8 red[0];
    u8 green[0];
    u8 blue[0];
};

struct phys_chunk {
    u32 pixels_per_unit_x [[comment("Number of pixels per physical unit (typically, 1 meter) by X\naxis.")]];
    u32 pixels_per_unit_y [[comment("Number of pixels per physical unit (typically, 1 meter) by Y\naxis.")]];
    u8 unit;
    u8 dots_per_inch_x[0];
    u8 dots_per_inch_y[0];
};

struct splt_chunk {
    strz palette_name [[comment("Any convenient name for referring to the palette. It is\ncase-sensitive. The palette name may aid the choice of the appropriate\nsuggested palette when more than one appears in a PNG datastream.\n\nPalett")]];
    u8 sample_depth;
    splt_entry entries[while(std::mem::tell() < std::mem::size())] [[comment("There may be any number of entries. Entries must appear \"in decreasing\norder of frequency\" (note: strictly speaking, I think the W3C\nspecification actually meant \"non-increasing\"). There is no\nrequire")]];
};

struct splt_entry {
    if (parent.sample_depth == 8) {
        u8 red;
    }
    if (parent.sample_depth == "_") {
        u16 red;
    }
    if (parent.sample_depth == 8) {
        u8 green;
    }
    if (parent.sample_depth == "_") {
        u16 green;
    }
    if (parent.sample_depth == 8) {
        u8 blue;
    }
    if (parent.sample_depth == "_") {
        u16 blue;
    }
    if (parent.sample_depth == 8) {
        u8 alpha [[comment("An alpha value of 0 means fully transparent. An alpha value of 255\n(when `_parent.sample_depth` is 8) or 65535 (when\n`_parent.sample_depth` is 16) means fully opaque.")]];
    }
    if (parent.sample_depth == "_") {
        u16 alpha [[comment("An alpha value of 0 means fully transparent. An alpha value of 255\n(when `_parent.sample_depth` is 8) or 65535 (when\n`_parent.sample_depth` is 16) means fully opaque.")]];
    }
    u16 freq [[comment("Each frequency value is proportional to the fraction of the pixels in\nthe image for which that palette entry is the closest match in RGBA\nspace, before the image has been composited against any backgr")]];
};

struct exif_chunk {
    exif exif;
};

struct time_chunk {
    u16 year;
    u8 month;
    u8 day;
    u8 hour;
    u8 minute;
    u8 second;
};

struct international_text_chunk {
    strz keyword [[comment("Indicates the type of information represented by the text string.\n\nKeywords must consist exclusively of printable ISO-8859-1 (Latin-1)\ncharacters and spaces; that is, only code points 0x20-0x7E and\n0x")]];
    u8 compression_flag [[comment("0 = text is uncompressed, 1 = text is compressed with a\nmethod specified in `compression_method`.")]];
    u8 compression_method;
    strz language_tag [[comment("Human language used in the `translated_keyword` and `text` fields.\n\nFrom the [official\nspecification](https://www.w3.org/TR/2025/REC-png-3-20250624/#11iTXt):\n\n> The language tag is a well-formed langu")]];
    strz translated_keyword [[comment("The keyword (`keyword`) translated into the language specified in\n`language_tag`.\n\nIt must not contain a zero byte (U+0000 NULL character). Line breaks\nshould not appear. The remaining control charact")]];
    if (compression_flag == 0) international_text text_plain;
    if (compression_flag == 1) international_text text_zlib;
    u8 text[0];
};

struct international_text {
    char value[0] [[comment("Text string (the \"value\" of this key-value pair), written in language\nspecified in `_parent.language_tag`.\n\nAlthough it is not null-terminated (unlike other textual data in the\n`iTXt` chunk), it must ")]];
};

struct text_chunk {
    strz keyword [[comment("Indicates the type of information represented by the text string.\n\nKeywords must consist exclusively of printable ISO-8859-1 (Latin-1)\ncharacters and spaces; that is, only code points 0x20-0x7E and\n0x")]];
    char text[0] [[comment("Text string (the \"value\" of this key-value pair).\n\nAlthough it is not null-terminated (unlike the keyword), it must not\ncontain a zero byte (U+0000 NULL character). A newline should be\nrepresented by ")]];
};

struct compressed_text_chunk {
    strz keyword [[comment("Indicates the type of information represented by the text string.\n\nKeywords must consist exclusively of printable ISO-8859-1 (Latin-1)\ncharacters and spaces; that is, only code points 0x20-0x7E and\n0x")]];
    u8 compression_method;
    compressed_text text;
};

struct compressed_text {
    char value[0] [[comment("Text string (the \"value\" of this key-value pair).\n\nAlthough it is not null-terminated (unlike the keyword), it must not\ncontain a zero byte (U+0000 NULL character). A newline should be\nrepresented by ")]];
};

struct animation_control_chunk {
    u32 num_frames [[comment("Number of frames, must be equal to the number of `fcTL` chunks (i.e.\n`frame_control_chunk` objects)")]];
    u32 num_plays [[comment("Number of times to loop, 0 indicates infinite looping.")]];
};

struct frame_control_chunk {
    u32 sequence_number [[comment("Sequence number of the animation chunk, starting from 0.\n\nThe `fcTL` and `fdAT` chunks have a 4-byte sequence number. Both chunk\ntypes share the sequence. The purpose of this number is to detect (and\n")]];
    u32 width [[comment("Width of the following frame")]];
    u32 height [[comment("Height of the following frame")]];
    u32 x_offset [[comment("X position at which to render the following frame")]];
    u32 y_offset [[comment("Y position at which to render the following frame")]];
    u16 delay_num [[comment("Frame delay fraction numerator")]];
    u16 delay_den [[comment("Frame delay fraction denominator")]];
    u8 dispose_op [[comment("Type of frame area disposal to be done after rendering this frame")]];
    u8 blend_op [[comment("Type of frame area rendering for this frame")]];
    u8 delay[0];
};

struct frame_data_chunk {
    u32 sequence_number [[comment("Sequence number of the animation chunk, starting from 0.\n\nThe `fcTL` and `fdAT` chunks have a 4-byte sequence number. Both chunk\ntypes share the sequence. The purpose of this number is to detect (and\n")]];
    u8 frame_data[0];
};

struct adobe_fireworks_chunk {
    u8 preview_data[0];
};

struct evernote_skmf_chunk {
    char json[0] [[comment("JSON document with information about editable annotations (text,\nlines, paths, etc.) in Evernote/Skitch.\n\nIt refers to the original image stored in the `skRf` chunk (which\nusually follows immediately ")]];
};

struct evernote_skrf_chunk {
    u8 uuid[16] [[comment("Random UUIDv4 value used to identify the image. It is referenced by\nthe `skMf` chunk - see the documentation for the `json` field in\n`evernote_skmf_chunk`.")]];
    u8 orig_img[0];
};

struct atch_chunk {
    strz file_name [[comment("From the [official\nspecification](https://github.com/skeeto/scratch/tree/58470254f4a95cdf7a53888e405c851c21eb2cae/pngattach#atch-chunk-specification):\n\n> The name can be any length that fits in the ch")]];
    u8 compression;
    u8 data_plain[0];
    u8 data_zlib[0];
    u8 data[0];
};

u8 magic[0];
u32 ihdr_len;
u8 ihdr_type[0];
ihdr_chunk ihdr;
u32 ihdr_crc;
chunk chunks[while(std::mem::tell() < std::mem::size())];
