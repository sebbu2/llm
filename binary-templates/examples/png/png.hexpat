#pragma description PNG (Portable Network Graphics) file
#pragma endian big

enum color_type : u32 {
    0 = greyscale,
    2 = truecolor,
    3 = indexed,
    4 = greyscale_alpha,
    6 = truecolor_alpha,
};

enum phys_unit : u32 {
    0 = unknown,
    1 = meter,
};

enum compression_methods : u32 {
    0 = zlib,
};

enum dispose_op_values : u32 {
    0 = {'id': 'none', '-orig-id': 'APNG_DISPOSE_OP_NONE', 'doc': 'No disposal is done on this frame before rendering the next;\nthe contents of the output buffer are left as is.\n', 'doc-ref': 'https://www.w3.org/TR/png/#fcTL-chunk'},
    1 = {'id': 'background', '-orig-id': 'APNG_DISPOSE_OP_BACKGROUND', 'doc': "The frame's region of the output buffer is to be cleared to\nfully transparent black before rendering the next frame.\n", 'doc-ref': 'https://www.w3.org/TR/png/#fcTL-chunk'},
    2 = {'id': 'previous', '-orig-id': 'APNG_DISPOSE_OP_PREVIOUS', 'doc': "The frame's region of the output buffer is to be reverted\nto the previous contents before rendering the next frame.\n", 'doc-ref': 'https://www.w3.org/TR/png/#fcTL-chunk'},
};

enum blend_op_values : u32 {
    0 = {'id': 'source', '-orig-id': 'APNG_BLEND_OP_SOURCE', 'doc': "All color components of the frame, including alpha,\noverwrite the current contents of the frame's output buffer region.\n", 'doc-ref': 'https://www.w3.org/TR/png/#fcTL-chunk'},
    1 = {'id': 'over', '-orig-id': 'APNG_BLEND_OP_OVER', 'doc': 'The frame is composited onto the output buffer based on its alpha, using\na simple OVER operation as described in [Alpha Channel\nProcessing](https://www.w3.org/TR/png/#13Alpha-channel-processing).\n', 'doc-ref': 'https://www.w3.org/TR/png/#fcTL-chunk'},
};

enum filter_method : u32 {
    0 = {'id': 'base', '-orig-id': 'PNG_FILTER_TYPE_BASE', 'doc': 'Single row per-byte filtering', 'doc-ref': ['https://github.com/pnggroup/libpng/blob/dd5d363ae1fc7778f2734bf51b10d3fe65028671/png.h#L599', 'https://www.w3.org/TR/png/#9Filter-types']},
};

enum interlace_method : u32 {
    0 = none,
    1 = adam7,
};

struct chunk {
    u32 len;
    u8 type_raw[4] [[comment("Each byte of a chunk type is restricted to the hexadecimal values
0x41..0x5a and 0x61..0x7a, i.e. uppercase and lowercase ASCII letters
(`A-Z` and `a-z`).")]];
    u8 body[len] [[comment("switch on type")]];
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
    u8 color_primaries [[comment("values above 22 are reserved, see
<https://github.com/pnggroup/pngcheck/blob/bd33ad6490269df07cac81e5305f4ebf56c2b637/pngcheck.c#L3322-L3325>")]];
    u8 transfer_function [[comment("values above 18 are reserved, see
<https://github.com/pnggroup/pngcheck/blob/bd33ad6490269df07cac81e5305f4ebf56c2b637/pngcheck.c#L3326-L3329>")]];
    u8 matrix_coefficients [[comment("From the [official
specification](https://www.w3.org/TR/2025/REC-png-3-20250624/#cICP-chunk):

> RGB is currently the only supported color model in PNG, and as such
> `Matrix Coefficients` shall be se")]];
    u8 video_full_range_flag [[comment("From the [official
specification](https://www.w3.org/TR/2025/REC-png-3-20250624/#cICP-chunk):

> If `Video Full Range Flag` value is `1`, then the image is a
> full-range image. Typically, images in t")]];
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
    u32 gamma_int [[comment("Image gamma multiplied by 100000 (a gamma value of 1/2.2 is stored as
45455)")]];
    u8 gamma[0];
    u8 inv_gamma[0];
};

struct iccp_chunk {
    strz profile_name [[comment("Any convenient name for referring to the profile. It is
case-sensitive.

Profile names must contain only printable ISO-8859-1 (Latin-1)
characters and spaces; that is, only code points 0x20-0x7E and
0")]];
    u8 compression_method;
    icc_4 profile [[comment("Embedded ICC profile.

The color space of the ICC profile must be:

* an RGB color space for color images (color types
  `color_type::truecolor` = 2, `color_type::indexed` = 3, and
  `color_type::true")]];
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
    u8 significant_bits[0] [[comment("switch on root.ihdr.color_type")]];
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
    u8 bkgd[0] [[comment("switch on root.ihdr.color_type")]];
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
    u16 usage_freqs[while(std::mem::tell() < std::mem::size())] [[comment("Usage frequencies of each color in the palette.

There must be exactly one entry for each entry in the `PLTE` chunk. Each
entry is proportional to the fraction of pixels in the image that have
that pa")]];
};

struct trns_chunk {
    if (root.ihdr.color_type == color_type.indexed) u8 palette_alphas[while(std::mem::tell() < std::mem::size())] [[comment("Alpha values associated with palette entries in the `PLTE` chunk.

Each entry indicates that pixels of the corresponding palette index
shall be treated as having the specified alpha value. Alpha value")]];
    u8 transparent_color[0] [[comment("Pixels of the specified grey sample value or RGB sample values are
treated as transparent (equivalent to alpha value 0); all other pixels
are to be treated as fully opaque (alpha value `2^{bitdepth} -"), comment("switch on root.ihdr.color_type")]];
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
    u32 pixels_per_unit_x [[comment("Number of pixels per physical unit (typically, 1 meter) by X
axis.")]];
    u32 pixels_per_unit_y [[comment("Number of pixels per physical unit (typically, 1 meter) by Y
axis.")]];
    u8 unit;
    u8 dots_per_inch_x[0];
    u8 dots_per_inch_y[0];
};

struct splt_chunk {
    strz palette_name [[comment("Any convenient name for referring to the palette. It is
case-sensitive. The palette name may aid the choice of the appropriate
suggested palette when more than one appears in a PNG datastream.

Palett")]];
    u8 sample_depth;
    splt_entry entries[while(std::mem::tell() < std::mem::size())] [[comment("There may be any number of entries. Entries must appear "in decreasing
order of frequency" (note: strictly speaking, I think the W3C
specification actually meant "non-increasing"). There is no
require")]];
};

struct splt_entry {
    u8 red[0] [[comment("switch on parent.sample_depth")]];
    u8 green[0] [[comment("switch on parent.sample_depth")]];
    u8 blue[0] [[comment("switch on parent.sample_depth")]];
    u8 alpha[0] [[comment("An alpha value of 0 means fully transparent. An alpha value of 255
(when `_parent.sample_depth` is 8) or 65535 (when
`_parent.sample_depth` is 16) means fully opaque."), comment("switch on parent.sample_depth")]];
    u16 freq [[comment("Each frequency value is proportional to the fraction of the pixels in
the image for which that palette entry is the closest match in RGBA
space, before the image has been composited against any backgr")]];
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
    strz keyword [[comment("Indicates the type of information represented by the text string.

Keywords must consist exclusively of printable ISO-8859-1 (Latin-1)
characters and spaces; that is, only code points 0x20-0x7E and
0x")]];
    u8 compression_flag [[comment("0 = text is uncompressed, 1 = text is compressed with a
method specified in `compression_method`.")]];
    u8 compression_method;
    strz language_tag [[comment("Human language used in the `translated_keyword` and `text` fields.

From the [official
specification](https://www.w3.org/TR/2025/REC-png-3-20250624/#11iTXt):

> The language tag is a well-formed langu")]];
    strz translated_keyword [[comment("The keyword (`keyword`) translated into the language specified in
`language_tag`.

It must not contain a zero byte (U+0000 NULL character). Line breaks
should not appear. The remaining control charact")]];
    if (compression_flag == 0) international_text text_plain;
    if (compression_flag == 1) international_text text_zlib;
    u8 text[0];
};

struct international_text {
    char value[0] [[comment("Text string (the "value" of this key-value pair), written in language
specified in `_parent.language_tag`.

Although it is not null-terminated (unlike other textual data in the
`iTXt` chunk), it must ")]];
};

struct text_chunk {
    strz keyword [[comment("Indicates the type of information represented by the text string.

Keywords must consist exclusively of printable ISO-8859-1 (Latin-1)
characters and spaces; that is, only code points 0x20-0x7E and
0x")]];
    char text[0] [[comment("Text string (the "value" of this key-value pair).

Although it is not null-terminated (unlike the keyword), it must not
contain a zero byte (U+0000 NULL character). A newline should be
represented by ")]];
};

struct compressed_text_chunk {
    strz keyword [[comment("Indicates the type of information represented by the text string.

Keywords must consist exclusively of printable ISO-8859-1 (Latin-1)
characters and spaces; that is, only code points 0x20-0x7E and
0x")]];
    u8 compression_method;
    compressed_text text;
};

struct compressed_text {
    char value[0] [[comment("Text string (the "value" of this key-value pair).

Although it is not null-terminated (unlike the keyword), it must not
contain a zero byte (U+0000 NULL character). A newline should be
represented by ")]];
};

struct animation_control_chunk {
    u32 num_frames [[comment("Number of frames, must be equal to the number of `fcTL` chunks (i.e.
`frame_control_chunk` objects)")]];
    u32 num_plays [[comment("Number of times to loop, 0 indicates infinite looping.")]];
};

struct frame_control_chunk {
    u32 sequence_number [[comment("Sequence number of the animation chunk, starting from 0.

The `fcTL` and `fdAT` chunks have a 4-byte sequence number. Both chunk
types share the sequence. The purpose of this number is to detect (and
")]];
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
    u32 sequence_number [[comment("Sequence number of the animation chunk, starting from 0.

The `fcTL` and `fdAT` chunks have a 4-byte sequence number. Both chunk
types share the sequence. The purpose of this number is to detect (and
")]];
    u8 frame_data[0];
};

struct adobe_fireworks_chunk {
    u8 preview_data[0];
};

struct evernote_skmf_chunk {
    char json[0] [[comment("JSON document with information about editable annotations (text,
lines, paths, etc.) in Evernote/Skitch.

It refers to the original image stored in the `skRf` chunk (which
usually follows immediately ")]];
};

struct evernote_skrf_chunk {
    u8 uuid[16] [[comment("Random UUIDv4 value used to identify the image. It is referenced by
the `skMf` chunk - see the documentation for the `json` field in
`evernote_skmf_chunk`.")]];
    u8 orig_img[0];
};

struct atch_chunk {
    strz file_name [[comment("From the [official
specification](https://github.com/skeeto/scratch/tree/58470254f4a95cdf7a53888e405c851c21eb2cae/pngattach#atch-chunk-specification):

> The name can be any length that fits in the ch")]];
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
