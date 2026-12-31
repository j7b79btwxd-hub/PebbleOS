/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/string.h>
#include <pbl/util/struct.h>

#include <pebble/graphics/animation/gdraw_command_transforms.h>
#include <pebble/ui/kino/reel_tint.h>

typedef struct TintDrawCommandProcessor {
  GDrawCommandProcessor draw_command_processor;
  GColor8 *luminance_tint_lookup_table;
} TintDrawCommandProcessor;

static void prv_tint_command(GDrawCommandProcessor *processor, GDrawCommand *processed_command,
                             [[maybe_unused]] size_t processed_command_max_size,
                             [[maybe_unused]] const GDrawCommandList *list,
                             [[maybe_unused]] const GDrawCommand *command) {
  TintDrawCommandProcessor *processor_with_data = (TintDrawCommandProcessor *)processor;
  const GColor8 *luminance_tint_lookup_table = processor_with_data->luminance_tint_lookup_table;

  // Luminance tint the fill color
  const GColor fill_color = gdraw_command_get_fill_color(processed_command);
  const GColor tinted_fill_color = gcolor_perform_lookup_using_color_luminance_and_multiply_alpha(
      fill_color, luminance_tint_lookup_table);
  gdraw_command_replace_color(processed_command, fill_color, tinted_fill_color);
  gdraw_command_set_fill_color(processed_command, tinted_fill_color);

  // Luminance tint the stroke color
  const GColor stroke_color = gdraw_command_get_stroke_color(processed_command);
  const GColor tinted_stroke_color = gcolor_perform_lookup_using_color_luminance_and_multiply_alpha(
      stroke_color, luminance_tint_lookup_table);
  gdraw_command_set_stroke_color(processed_command, tinted_stroke_color);
}

typedef struct TintBitmapProcessor {
  GBitmapProcessor bitmap_processor;
  GCompOp saved_compositing_mode;
  GColor saved_tint_color;
  GColor tint_color;
} TintBitmapProcessor;

static void prv_bitmap_pre(GBitmapProcessor *processor, GContext *ctx,
                           [[maybe_unused]] const GBitmap **bitmap_to_use,
                           [[maybe_unused]] GRect *global_grect_to_use) {
  TintBitmapProcessor *processor_with_data = (TintBitmapProcessor *)processor;
  // Save the current compositing mode and tint color
  processor_with_data->saved_compositing_mode = ctx->draw_state.compositing_mode;
  processor_with_data->saved_tint_color = ctx->draw_state.tint_color;
  // Set the compositing mode so that we luminance tint the icon to the specified color
  ctx->draw_state.compositing_mode = GCompOpTintLuminance;
  ctx->draw_state.tint_color = processor_with_data->tint_color;
}

static void prv_bitmap_post(GBitmapProcessor *processor, GContext *ctx,
                            [[maybe_unused]] const GBitmap *bitmap_used,
                            [[maybe_unused]] const GRect *global_clipped_grect_used) {
  TintBitmapProcessor *processor_with_data = (TintBitmapProcessor *)processor;
  // Restore the saved compositing mode and tint color
  ctx->draw_state.compositing_mode = processor_with_data->saved_compositing_mode;
  ctx->draw_state.tint_color = processor_with_data->saved_tint_color;
}

void kino_reel_draw_tinted(KinoReel *reel, GContext *ctx, GPoint offset, GColor tint_color) {
  TintBitmapProcessor tint_bitmap = {
    .bitmap_processor =
        {
          .pre = prv_bitmap_pre,
          .post = prv_bitmap_post,
        },
    .tint_color = tint_color,
  };

  GColor8 luminance_tint_lookup_table[GCOLOR8_COMPONENT_NUM_VALUES] = {};
  gcolor_tint_luminance_lookup_table_init(tint_color, luminance_tint_lookup_table);

  TintDrawCommandProcessor tint_commands = {
    .draw_command_processor.command = prv_tint_command,
    .luminance_tint_lookup_table = luminance_tint_lookup_table,
  };

  KinoReelProcessor processor = {
    .bitmap_processor = &tint_bitmap.bitmap_processor,
    .draw_command_processor = &tint_commands.draw_command_processor,
  };

  kino_reel_draw_processed(reel, ctx, offset, &processor);
}
