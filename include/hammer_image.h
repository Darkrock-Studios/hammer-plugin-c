// Image references in Markdown, needing no allocation, and an image's bytes read and written raw.
// Hammer shows a project image as `![image](hammer://image/<id>)`, or with the destination in angle
// brackets, `<hammer://image/<id>>`; the alt text means nothing. Get an image's bytes with
// hammer_image_bytes, by its id. A reference may carry the image's layout after a `?`, `hammer://image/<id>?w=50&align=left`, which
// hammer_image_layout reads, and an export's prose block for an image carries it as "width" and
// "align", which hammer_image_block_layout reads.
//
//   uint64_t at = 0;
//   int32_t id;
//   while ((id = hammer_next_image_id(markdown, &at)) >= 0) ...
#ifndef HAMMER_IMAGE_H
#define HAMMER_IMAGE_H

#include "hammer_json.h"
#include "hammer_out.h"
#include "hammer_text.h"

#define HAMMER_IMAGE_PREFIX "hammer://image/"
#define HAMMER_IMAGE_PREFIX_LENGTH (sizeof HAMMER_IMAGE_PREFIX - 1)

static inline int hammer_image_word_byte(unsigned char c) {
  return hammer_is_ascii_letter((char)c) || hammer_is_digit((char)c) || c == '_';
}

// Whether `hammer://image/` starts at byte i; freestanding builds have no memcmp.
static inline int hammer_image_prefix_at(HammerText text, uint64_t i) {
  if (i > text.length || text.length - i < HAMMER_IMAGE_PREFIX_LENGTH) return 0;
  for (uint64_t k = 0; k < HAMMER_IMAGE_PREFIX_LENGTH; k++) {
    if (text.data[i + k] != HAMMER_IMAGE_PREFIX[k]) return 0;
  }
  return 1;
}

// The id in the digits [start, end) of a text, or -1 when they are none or too many for an int32_t.
static inline int32_t hammer_image_digits(HammerText text, uint64_t start, uint64_t end) {
  if (end == start) return -1;
  int64_t id = 0;
  for (uint64_t i = start; i < end; i++) {
    id = id * 10 + (text.data[i] - '0');
    if (id > INT32_MAX) return -1;
  }
  return (int32_t)id;
}

// Where a reference's id and its settings (what follows the `?`) are, as byte offsets into it. 0 when it
// names no image: another scheme, an id that is empty, not all ASCII digits, or too large for an int32_t,
// or settings holding anything but ASCII letters, digits, `=`, and `&`.
static inline int hammer_image_split(HammerText reference, int32_t *id, uint64_t *settings, uint64_t *end) {
  uint64_t start = 0;
  *end = reference.length;
  if (*end >= 2 && reference.data[0] == '<' && reference.data[*end - 1] == '>') {
    start++;
    (*end)--;
  }
  if (*end - start < HAMMER_IMAGE_PREFIX_LENGTH || !hammer_image_prefix_at(reference, start)) return 0;
  start += HAMMER_IMAGE_PREFIX_LENGTH;
  uint64_t digits_end = start;
  while (digits_end < *end && hammer_is_digit(reference.data[digits_end])) digits_end++;
  *settings = digits_end;
  if (digits_end < *end) {
    if (reference.data[digits_end] != '?') return 0;
    *settings = digits_end + 1;
    for (uint64_t i = *settings; i < *end; i++) {
      char c = reference.data[i];
      if (!hammer_is_ascii_letter(c) && !hammer_is_digit(c) && c != '=' && c != '&') return 0;
    }
  }
  *id = hammer_image_digits(reference, start, digits_end);
  return *id >= 0;
}

// The image id a reference names: `hammer://image/3`, or `<hammer://image/3>`, is 3, and so is
// `hammer://image/3?w=50&align=left`, whose settings follow the id. -1 for anything else, such as another
// scheme, an id that is empty, not all ASCII digits, or too large for an int32_t, or settings holding
// anything but ASCII letters, digits, `=`, and `&`.
static inline int32_t hammer_image_id(HammerText reference) {
  int32_t id;
  uint64_t settings, end;
  return hammer_image_split(reference, &id, &settings, &end) ? id : -1;
}

// How an image is laid out on its line: width_percent, 1 to 100, of the text width, or 0 for the default
// (70%), and the side it sits against. The default layout is all zeros.
#define HAMMER_IMAGE_ALIGN_CENTER 0
#define HAMMER_IMAGE_ALIGN_LEFT 1
#define HAMMER_IMAGE_ALIGN_RIGHT 2

typedef struct {
  int32_t width_percent;
  int align; // HAMMER_IMAGE_ALIGN_*, where CENTER is the default
} HammerImageLayout;

static inline int hammer_image_text_is(const char *data, uint64_t length, const char *literal) {
  uint64_t i = 0;
  for (; i < length && literal[i]; i++) {
    char c = data[i] >= 'A' && data[i] <= 'Z' ? (char)(data[i] + 32) : data[i];
    if (c != literal[i]) return 0;
  }
  return i == length && !literal[i];
}

static inline int hammer_image_align(const char *data, uint64_t length) {
  if (hammer_image_text_is(data, length, "left")) return HAMMER_IMAGE_ALIGN_LEFT;
  if (hammer_image_text_is(data, length, "right")) return HAMMER_IMAGE_ALIGN_RIGHT;
  return HAMMER_IMAGE_ALIGN_CENTER;
}

// The layout a reference carries, `w` as a percentage from 1 to 100 and `align` as `left` or `right`.
// A setting Hammer does not know, or a value out of range, is left at its default, as is the layout of
// anything hammer_image_id reads no image from.
static inline HammerImageLayout hammer_image_layout(HammerText reference) {
  HammerImageLayout layout = {0, HAMMER_IMAGE_ALIGN_CENTER};
  int32_t id;
  uint64_t i, end;
  if (!hammer_image_split(reference, &id, &i, &end)) return layout;
  while (i < end) {
    uint64_t key = i, key_end = i;
    while (key_end < end && reference.data[key_end] != '=' && reference.data[key_end] != '&') key_end++;
    uint64_t value = key_end < end && reference.data[key_end] == '=' ? key_end + 1 : key_end;
    uint64_t value_end = value;
    while (value_end < end && reference.data[value_end] != '&') value_end++;
    if (key_end < end && reference.data[key_end] == '&') value_end = key_end;
    uint64_t key_length = key_end - key, value_length = value_end - value;
    if (hammer_image_text_is(reference.data + key, key_length, "w")) {
      int32_t width = 0;
      int digits = value_length > 0 && value_length <= 3;
      for (uint64_t k = value; k < value_end && digits; k++) {
        digits = hammer_is_digit(reference.data[k]);
        width = width * 10 + (reference.data[k] - '0');
      }
      layout.width_percent = digits && width >= 1 && width <= 100 ? width : 0;
    } else if (hammer_image_text_is(reference.data + key, key_length, "align")) {
      layout.align = hammer_image_align(reference.data + value, value_length);
    }
    i = value_end + 1;
  }
  return layout;
}

// The layout of an export's prose block, `{"type":"image","id":5,"name":"Map","width":50,"align":"left"}`:
// Hammer writes "width", 1 to 100 percent of the text width, and "align", "left" or "right", each only
// when the author set one, so either can be missing. A missing key, a value out of range, and any other
// block give the default.
static inline HammerImageLayout hammer_image_block_layout(const char *block, uint64_t length) {
  HammerImageLayout layout = {0, HAMMER_IMAGE_ALIGN_CENTER};
  HammerJson json;
  const char *raw;
  uint64_t raw_length;
  if (!hammer_json_find(block, length, "type", &json) || !hammer_json_string(&json, &raw, &raw_length) ||
      !hammer_json_key_is(raw, raw_length, "image")) {
    return layout;
  }
  if (hammer_json_find(block, length, "width", &json) && hammer_json_peek(&json) >= '0' &&
      hammer_json_peek(&json) <= '9') {
    int64_t width = hammer_json_int(&json);
    if (!json.error && width >= 1 && width <= 100) layout.width_percent = (int32_t)width;
  }
  if (hammer_json_find(block, length, "align", &json) && hammer_json_string(&json, &raw, &raw_length)) {
    layout.align = hammer_image_align(raw, raw_length);
  }
  return layout;
}

// The next image id a Markdown text refers to from byte *at on, moving *at past it; -1 when there are
// no more. It finds them in images, angle-bracket destinations, reference definitions
// (`[map]: hammer://image/3`), and code alike, as Hammer counts them, in order and once for each time
// they appear. A reference is `hammer://image/` and its digits where no letter, digit, `_`, `+`, `.`,
// or `-` comes just before it and no letter, digit, or `_` just after, so `hammer://image/12x` names
// none. An id too large for an int32_t names none either.
static inline int32_t hammer_next_image_id(HammerText text, uint64_t *at) {
  uint64_t i = *at < text.length ? *at : text.length;
  while (i + HAMMER_IMAGE_PREFIX_LENGTH <= text.length) {
    if (!hammer_image_prefix_at(text, i)) {
      i++;
      continue;
    }
    unsigned char before = i > 0 ? (unsigned char)text.data[i - 1] : 0;
    uint64_t start = i + HAMMER_IMAGE_PREFIX_LENGTH, end = start;
    while (end < text.length && hammer_is_digit(text.data[end])) end++;
    i = end;
    if (hammer_image_word_byte(before) || before == '+' || before == '.' || before == '-') continue;
    if (hammer_image_word_byte(hammer_byte(text, end))) continue;
    int32_t id = hammer_image_digits(text, start, end);
    if (id >= 0) {
      *at = end;
      return id;
    }
  }
  *at = text.length;
  return -1;
}

// The image operations' inputs, without "content". Strings are JSON string contents, escapes and all,
// as a request's are, so a project name read from one goes in as it is.
static inline void hammer_image_put_string(HammerBuffer *out, const char *key, HammerText value) {
  hammer_put_text(out, key);
  hammer_put_char(out, '"');
  hammer_put(out, value.data, value.length);
  hammer_put_char(out, '"');
}

// image.bytes's input, {"project":"Storm","id":3}.
static inline void hammer_put_image_bytes_input(HammerBuffer *out, HammerText project, int64_t id) {
  hammer_image_put_string(out, "{\"project\":", project);
  hammer_put_text(out, ",\"id\":");
  hammer_put_int(out, id);
  hammer_put_char(out, '}');
}

// image.add.bytes's input, {"project":"Storm","name":"Map","extension":"png"}.
static inline void hammer_put_image_add_input(HammerBuffer *out, HammerText project, HammerText name, HammerText extension) {
  hammer_image_put_string(out, "{\"project\":", project);
  hammer_image_put_string(out, ",\"name\":", name);
  hammer_image_put_string(out, ",\"extension\":", extension);
  hammer_put_char(out, '}');
}

// image.replace.bytes's input, {"project":"Storm","id":3,"extension":"png"}.
static inline void hammer_put_image_replace_input(HammerBuffer *out, HammerText project, int64_t id, HammerText extension) {
  hammer_image_put_string(out, "{\"project\":", project);
  hammer_put_text(out, ",\"id\":");
  hammer_put_int(out, id);
  hammer_image_put_string(out, ",\"extension\":", extension);
  hammer_put_char(out, '}');
}

#ifndef HAMMER_NATIVE
// Image id's bytes, through image.bytes: the reply's body, in hammer_alloc's memory. When the call
// fails, body is 0 and json holds the error. Needs Hammer 4.1 and image.bytes or content:read.
static inline HammerReply hammer_image_bytes(HammerText project, int64_t id) {
  HammerBuffer input = {0};
  hammer_put_image_bytes_input(&input, project, id);
  return hammer_reply_read(hammer_call("image.bytes", hammer_terminated(&input)));
}

// Adds an image to the project from length bytes, through image.add.bytes. extension is jpg, jpeg,
// png, webp, or svg, and must match the bytes. Returns a handle to the reply, as hammer_call does, whose
// output is the new image, {"id":9,"name":"Map","extension":"png","inUse":false}. Needs Hammer 4.1 and
// image.add.bytes or content:write.
static inline ExtismHandle hammer_image_add_bytes(HammerText project, HammerText name, HammerText extension,
                                                  const void *bytes, uint64_t length) {
  HammerBuffer input = {0};
  hammer_put_image_add_input(&input, project, name, extension);
  return hammer_call_with_bytes("image.add.bytes", hammer_terminated(&input), bytes, length);
}

// Replaces image id's bytes with length bytes, keeping its id, through image.replace.bytes. extension
// may differ from the image's current one. Returns a handle to the reply, as hammer_image_add_bytes
// does. Needs Hammer 4.1 and image.replace.bytes or content:write.
static inline ExtismHandle hammer_image_replace_bytes(HammerText project, int64_t id, HammerText extension,
                                                      const void *bytes, uint64_t length) {
  HammerBuffer input = {0};
  hammer_put_image_replace_input(&input, project, id, extension);
  return hammer_call_with_bytes("image.replace.bytes", hammer_terminated(&input), bytes, length);
}
#endif // HAMMER_NATIVE

#endif // HAMMER_IMAGE_H
