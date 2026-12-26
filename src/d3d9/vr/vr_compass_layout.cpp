#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "vr_compass_layout.h"
#include "vr_math.h"

namespace dxvk {

  namespace {

    constexpr float Pi    = 3.14159265f;
    constexpr float TwoPi = 6.2831853f;

    // The game's direction strip (glow_hud_comp_direction_strip.dds): 1024
    // texels for the whole circle, N at u = 0; its labels and line fill the
    // rows from 17 to 45 of 64, the line's glow rows 23 to 34
    constexpr float StripTexels   = 1024.0f;
    constexpr float StripRows     = 64.0f;
    constexpr float StripTop      = 12.0f;   // rows drawn, with some glow around
    constexpr float StripBottom   = 52.0f;
    constexpr float StripLineRow  = 28.5f;

    // The game's markers (glow_hud_compass_objective_marker.dds and
    // _pc_marker.dds, 64 x 64): the arrow covers x 5 to 32, y 6 to 45
    constexpr float MarkerSize    = 64.0f;
    constexpr float MarkerCentreX = 18.5f;
    constexpr float MarkerTop     = 6.0f;
    constexpr float MarkerBottom  = 45.0f;

    // A friend's marker, in shares of the markers' row height: the small
    // person's height, the health bar's gap below it and its thickness
    constexpr float FriendFigure   = 0.9f;
    constexpr float FriendBarGap   = 0.08f;
    constexpr float FriendBarThick = 0.11f;
    // Between a marker's edge and its distance, as beside the quest's arrow
    constexpr float DistanceSpace  = 0.12f;
    constexpr float FullTurn       = 6.2831853f;

    // Layout of the panel's image, in its pixels
    constexpr float StripY        = 2.0f;    // top of the strip
    constexpr float MarkerRowTop  = 98.0f;   // markers between this and the bottom
    constexpr float MarkerRowEnd  = 146.0f;
    // The quest's title and objective under the ammo counter: one capital
    // height for both lines, the space above the title and the line pitch
    constexpr float QuestTextCap  = 10.0f;
    constexpr float QuestGap      = 9.0f;
    constexpr float QuestLine     = 1.6f;
    constexpr float EdgeSpace     = 16.0f;   // markers held at an end stay this far inside
    constexpr float HeldAlpha     = 0.55f;   // a marker held at an end is fainter
    constexpr float DotRadius     = 6.0f;    // an actor's dot, at the full marker size

    // The health bar's row below the markers, and the game's HP meter
    // (glow_hp_bar.dds, 512 x 32): its line and ticks cover x 98 to 413, y 6 to 25
    // Lines drawn by FNVVR: the own strip and the health bar, alike
    constexpr float OwnLine     = 3.0f;    // thickness of the line, as the HP meter's
    constexpr float OwnGlow     = 9.0f;    // and of the faint glow around it
    constexpr float OwnTick     = 2.5f;    // width of the tick marks
    constexpr float OwnTickRise = 16.0f;   // their height above the line, at the full strip height

    constexpr float HealthSpace     = 8.0f;    // between the markers' bottom and the bar
    constexpr float HealthRowHeight = 30.0f;
    constexpr float MeterRowGap     = 5.0f;    // between the rows of health and meters
    constexpr float MeterShare      = 0.7f;    // the meters' row against the health bar's
    constexpr float MeterHalfGap    = 16.0f;   // between action points and radiation
    constexpr float HealthCapFull   = 17.0f;   // height of the "HP" label's capitals
    constexpr float HealthLabelGap  = 8.0f;
    constexpr float HealthEmpty     = 0.22f;   // brightness of the meter's empty part
    constexpr int32_t MaxRoundSlots = 30;      // an area per round up to this clip size
    constexpr int32_t LargeClipAreas = 10;     // the areas of a larger clip
    constexpr float AmmoFrameLine   = 2.0f;    // the ammo frame's line
    constexpr float AmmoDivider     = 2.0f;    // and its dividers
    constexpr float RoundOutline    = 1.5f;    // a spent cartridge's outline

    // A standing cartridge, its bottom centred at (x, bottom): the case, a
    // slightly narrower bullet and its tip narrowing to a point; filled, or
    // only its outline
    void drawCartridge(VrPaintList& list, float x, float bottom, float width, float height,
                       const VrColour& colour, bool filled) {
      float caseTop   = bottom - 0.6f * height;
      float bulletTop = bottom - 0.78f * height;
      float top       = bottom - height;
      float hw = 0.5f * width;
      float bw = 0.38f * width;
      float o  = std::min(RoundOutline, 0.3f * width);

      if (filled) {
        list.fillRect(x - hw, caseTop, x + hw, bottom, colour);
        list.fillRect(x - bw, bulletTop, x + bw, caseTop - 0.6f * o, colour);
      } else {
        list.fillRect(x - hw, bottom - o, x + hw, bottom, colour);
        list.fillRect(x - hw, caseTop, x + hw, caseTop + o, colour);
        list.fillRect(x - hw, caseTop + o, x - hw + o, bottom - o, colour);
        list.fillRect(x + hw - o, caseTop + o, x + hw, bottom - o, colour);
        list.fillRect(x - bw, bulletTop, x - bw + o, caseTop, colour);
        list.fillRect(x + bw - o, bulletTop, x + bw, caseTop, colour);
      }

      // The tip: rows narrowing from the bullet's width to a point
      int32_t rows = std::max(2, int32_t(std::ceil(bulletTop - top)));

      for (int32_t r = 0; r < rows; r++) {
        float y1 = bulletTop - float(r) * (bulletTop - top) / float(rows);
        float y0 = bulletTop - float(r + 1) * (bulletTop - top) / float(rows);
        float t  = (float(r) + 0.5f) / float(rows);
        float half = bw * std::sqrt(std::max(0.0f, 1.0f - t * t));

        if (filled || r + 1 == rows || half <= o)
          list.fillRect(x - half, y0, x + half, y1, colour);
        else {
          list.fillRect(x - half, y0, x - half + o, y1, colour);
          list.fillRect(x + half - o, y0, x + half, y1, colour);
        }
      }
    }
    constexpr float MeterTexels     = 512.0f;
    constexpr float MeterRows       = 32.0f;
    constexpr float MeterLeft       = 98.0f;
    constexpr float MeterRight      = 414.0f;
    constexpr float MeterTop        = 6.0f;
    constexpr float MeterBottom     = 26.0f;

    // A small triangle pointing up (level 1) or down, centred on x, y
    void paintLevelTriangle(VrPaintList& list, float x, float y, float size, int32_t level, const VrColour& colour) {
      float h = 0.5f * size;
      const float up[]   = { x, y - h,  x + h, y + h,  x - h, y + h };
      const float down[] = { x - h, y - h,  x + h, y - h,  x, y + h };
      list.fillPolygon(level > 0 ? up : down, 3, colour);
    }

    VrColour rgb(uint32_t colour, float alpha = 1.0f) {
      return { float((colour >> 16) & 0xFF) / 255.0f, float((colour >> 8) & 0xFF) / 255.0f,
        float(colour & 0xFF) / 255.0f, alpha };
    }

    float stripRowScale(const VrCompassConfig& config, float width);
    float markerRowTop(const VrCompassConfig& config, float width);
    float markerRowHeight(const VrCompassConfig& config);

    // Top of the health bar's row: just below the markers, which move with the
    // gap, the strip's height and their size, but always inside the image with
    // the meters' rows below it (the markers then keep above it)
    float healthRowTop(const VrCompassConfig& config, float width) {
      float gap   = config.backdrop ? config.markerGap : config.markerGapNoBackdrop;
      float top   = markerRowTop(config, width) + markerRowHeight(config) + std::min(gap, 14.0f) + HealthSpace;
      float light = std::clamp(config.stripHeight, 0.5f, 1.0f);
      // Below the health bar the meters' row, and left of it the quest's
      // text under the ammo counter, whichever is taller
      float quest = QuestGap + (1.0f + QuestLine) * QuestTextCap + 3.0f;
      float rows  = HealthRowHeight * light + MeterRowGap * light
                  + std::max(MeterShare * HealthRowHeight * light, quest);
      return std::min(top, float(VrCompassImage::Height) - rows - 1.0f);
    }

    // Top of the row below the health bar: the meters on the right, the
    // quest's text on the left
    float meterRowTop(const VrCompassConfig& config, float width) {
      float light = std::clamp(config.stripHeight, 0.5f, 1.0f);
      return healthRowTop(config, width) + (HealthRowHeight + MeterRowGap) * light;
    }

    // The right column of health and meters: where it is and how wide its
    // labels are, the widest of those shown, so that the bars line up
    struct MeterColumn {
      float left       = 0.0f;
      float right      = 0.0f;
      float labelWidth = 0.0f;
      float labelScale = 1.0f;
      float cap        = 0.0f;
      float rowHeight  = 0.0f;
    };

    MeterColumn meterColumn(const VrCompassConfig& config, float width, const VrPaintFont* font,
        const char* const* labels, uint32_t labelCount) {
      MeterColumn column;
      float group  = std::clamp(config.healthWidth, 0.1f, 1.0f) * width;
      column.left  = config.healthAlign == VrHealthAlign::Right
        ? width - EdgeSpace - group : 0.5f * (width - group);
      column.right = column.left + group;

      float light = std::clamp(config.stripHeight, 0.5f, 1.0f);
      column.cap       = HealthCapFull * light;
      column.rowHeight = HealthRowHeight * light;

      if (font) {
        float capitals = std::max(font->metrics.glyph('H').ascent, 1.0f);
        column.labelScale = column.cap / capitals;

        for (uint32_t i = 0; i < labelCount; i++)
          column.labelWidth = std::max(column.labelWidth, VrPaintList::measureText(*font, labels[i], column.labelScale));

        if (column.labelWidth > 0.0f)
          column.labelWidth += HealthLabelGap;
      }

      return column;
    }

    // Half of the right column for one meter, smaller than the health bar:
    // action points on the left, radiation on the right
    MeterColumn meterHalf(const MeterColumn& column, const VrPaintFont* font, const char* label, bool right) {
      MeterColumn half = column;
      float mid = 0.5f * (column.left + column.right);
      half.left       = right ? mid + 0.5f * MeterHalfGap : column.left;
      half.right      = right ? column.right : mid - 0.5f * MeterHalfGap;
      half.cap        = MeterShare * column.cap;
      half.rowHeight  = MeterShare * column.rowHeight;
      half.labelWidth = 0.0f;

      if (font) {
        float capitals = std::max(font->metrics.glyph('H').ascent, 1.0f);
        half.labelScale = half.cap / capitals;
        half.labelWidth = VrPaintList::measureText(*font, label, half.labelScale) + MeterShare * HealthLabelGap;
      }

      return half;
    }

    // A meter's row below the health bar, in its look: the label, a thin line
    // with a faint glow, its full part bright and the rest faint, and tick
    // marks rising from it (as dense as on the HP meter, or at the given
    // shares only, taller)
    void paintMeterRow(VrPaintList& list, const VrCompassConfig& config, const VrPaintFont* font,
        const MeterColumn& column, float top, const char* label, float fraction, const VrColour& c,
        const float* marks, uint32_t markCount) {
      float light = std::clamp(config.stripHeight, 0.5f, 1.0f);

      if (font)
        list.drawText(*font, label, column.left, top + 0.5f * (column.rowHeight + column.cap), column.labelScale, c);

      float x0 = column.left + column.labelWidth;
      float x1 = column.right;

      if (x1 - x0 < 8.0f)
        return;

      fraction = std::clamp(fraction, 0.0f, 1.0f);
      float xs   = x0 + (x1 - x0) * fraction;
      float line = top + 0.75f * column.rowHeight;
      float rise = 0.75f * OwnTickRise * light * column.rowHeight / (HealthRowHeight * light);

      auto part = [&] (float a, float b, const VrColour& colour) {
        if (b <= a)
          return;
        list.fillRect(a, line - 0.5f * OwnGlow, b, line + 0.5f * OwnGlow, colour.faded(0.15f));
        list.fillRect(a, line - 0.5f * OwnLine, b, line + 0.5f * OwnLine, colour.faded(0.9f));
      };

      part(x0, xs, c);
      part(xs, x1, c.faded(HealthEmpty));

      auto tick = [&] (float share, float height) {
        float x = x0 + (x1 - x0) * share;
        list.fillRect(x - 0.5f * OwnTick, line - height, x + 0.5f * OwnTick, line,
          x <= xs + 0.5f ? c : c.faded(HealthEmpty));
      };

      if (!marks) {
        constexpr uint32_t Ticks = 7;

        for (uint32_t i = 0; i <= Ticks; i++)
          tick(float(i) / float(Ticks), rise);
      } else {
        tick(0.0f, 0.6f * rise);
        tick(1.0f, 0.6f * rise);

        for (uint32_t i = 0; i < markCount; i++)
          tick(marks[i], 1.2f * rise);
      }
    }

    // The label "HP" and the meter, its full part bright and the rest faint
    void paintHealth(VrPaintList& list, const VrCompassConfig& config, const VrPaintFont* font,
        const VrImage* meter, const VrHealthState& health, const MeterColumn& column) {
      float width    = float(list.width());
      float fraction = std::clamp(health.fraction, 0.0f, 1.0f);
      // The heartbeat: the same opaque bar, blended towards the dark colour
      float    p     = std::clamp(health.pulse, 0.0f, 1.0f);
      VrColour full  = vrHealthColour(config, fraction);
      VrColour dark  = rgb(config.healthPulseColour);
      VrColour c     = { dark.r + (full.r - dark.r) * p, dark.g + (full.g - dark.g) * p,
                         dark.b + (full.b - dark.b) * p, dark.a + (full.a - dark.a) * p };

      // As light as the strip: thinner with it
      float light        = std::clamp(config.stripHeight, 0.5f, 1.0f);
      float HealthRowTop = healthRowTop(config, width);
      float rowHeight    = column.rowHeight;
      float HealthRowEnd = HealthRowTop + rowHeight;

      if (font)
        list.drawText(*font, "HP", column.left, HealthRowTop + 0.5f * (rowHeight + column.cap), column.labelScale, c);

      float x0 = column.left + column.labelWidth;
      float x1 = column.right;

      if (x1 - x0 < 8.0f)
        return;

      float xs = x0 + (x1 - x0) * fraction;

      if (meter && config.healthPicture) {
        // The meter's visible part stretched over the row, cut where the health ends
        float u0 = MeterLeft / MeterTexels;
        float u1 = MeterRight / MeterTexels;
        float v0 = MeterTop / MeterRows;
        float v1 = MeterBottom / MeterRows;
        float us = u0 + (u1 - u0) * fraction;

        if (xs > x0)
          list.drawImage(*meter, VrPaintImageUse::Shape, x0, HealthRowTop, xs, HealthRowEnd, u0, v0, us, v1, c);
        if (xs < x1)
          list.drawImage(*meter, VrPaintImageUse::Shape, xs, HealthRowTop, x1, HealthRowEnd, us, v0, u1, v1,
            c.faded(HealthEmpty));
      } else {
        // Drawn as the own strip: a thin line with a faint glow, and tick marks
        // rising from it as densely as on the game's HP meter
        float line = HealthRowTop + 0.75f * rowHeight;
        float rise = 0.75f * OwnTickRise * light;
        constexpr uint32_t Ticks = 14;

        auto part = [&] (float a, float b, const VrColour& colour) {
          if (b <= a)
            return;
          list.fillRect(a, line - 0.5f * OwnGlow, b, line + 0.5f * OwnGlow, colour.faded(0.15f));
          list.fillRect(a, line - 0.5f * OwnLine, b, line + 0.5f * OwnLine, colour.faded(0.9f));
        };

        if (config.healthEcg) {
          // An ECG trace in the full part, the rest a faint flat line. Its
          // spike reaches nearly to the row's top, its dips stay in the row.
          part(xs, x1, c.faded(HealthEmpty));
          list.fillRect(x0, line - 0.5f * OwnGlow, xs, line + 0.5f * OwnGlow, c.faded(0.15f));

          float beat = std::max(std::clamp(config.healthEcgBeat, 0.05f, 1.0f) * (x1 - x0), 8.0f);
          float up   = 0.85f * (line - HealthRowTop);
          float half = 0.5f * OwnLine;
          float prevX = x0;
          float prevY = line - up * vrEcgWave(std::fmod(health.ecg, 1.0f));

          for (float x = x0 + 1.0f; x <= xs + 0.01f; x += 1.0f) {
            float u = (x - x0) / beat + health.ecg;
            float y = std::clamp(line - up * vrEcgWave(u - std::floor(u)), HealthRowTop, HealthRowEnd);

            // A quad along the segment, as wide as the strip's line
            float dx = x - prevX;
            float dy = y - prevY;
            float len = std::max(std::sqrt(dx * dx + dy * dy), 1.0e-3f);
            float nx = -dy / len * half;
            float ny =  dx / len * half;
            float quad[8] = { prevX + nx, prevY + ny, x + nx, y + ny, x - nx, y - ny, prevX - nx, prevY - ny };
            list.fillPolygon(quad, 4, c);
            // Round the joint, so that steep turns show no gaps
            list.fillRect(x - half, y - half, x + half, y + half, c);
            prevX = x;
            prevY = y;
          }
          return;
        }

        part(x0, xs, c);
        part(xs, x1, c.faded(HealthEmpty));

        for (uint32_t i = 0; i <= Ticks; i++) {
          float x = x0 + (x1 - x0) * float(i) / float(Ticks);
          list.fillRect(x - 0.5f * OwnTick, line - rise, x + 0.5f * OwnTick, line,
            x <= xs + 0.5f ? c : c.faded(HealthEmpty));
        }
      }
    }

    // The drawn weapon's rounds at the strip's left end, in the health bar's
    // row: "loaded/size", a frame with an area per round between dividers
    // (loaded ones from the left filled faintly, spent ones empty; a large
    // clip filled as a share with fewer dividers) and the rounds left; or
    // the numbers only. No two shapes overlap, so no line is brighter where
    // they would meet.
    void paintAmmo(VrPaintList& list, const VrCompassConfig& config, const VrPaintFont* font,
        const VrColour& hud, const VrAmmoState& ammo) {
      float width = float(list.width());
      float group = std::clamp(config.ammoWidth, 0.1f, 1.0f) * width;
      float left  = EdgeSpace;
      float right = left + group;

      // Clear of a centred or wide health bar in the same row
      if (config.health || config.actionPoints) {
        float healthGroup = std::clamp(config.healthWidth, 0.1f, 1.0f) * width;
        float healthLeft  = config.healthAlign == VrHealthAlign::Right
          ? width - EdgeSpace - healthGroup : 0.5f * (width - healthGroup);
        right = std::min(right, healthLeft - 2.0f * EdgeSpace);
      }

      if (right - left < 4.0f * EdgeSpace)
        return;

      float light = std::clamp(config.stripHeight, 0.5f, 1.0f);
      float top   = healthRowTop(config, width);
      float rowHeight = HealthRowHeight * light;
      float cap   = HealthCapFull * light;
      float text  = 1.2f * cap;                       // height of the numbers
      float base  = top + 0.5f * (rowHeight + cap);   // their baseline, as the "HP" label's

      auto bandColour = [&] (uint32_t band) {
        return band == 2 ? rgb(config.healthCriticalColour) : band == 1 ? rgb(config.healthLowColour) : hud;
      };

      int32_t capacity = std::max(ammo.capacity, 1);
      int32_t clip     = std::clamp(ammo.clip, 0, capacity);
      VrColour clipColour    = bandColour(vrAmmoClipBand(config, ammo));
      VrColour reserveColour = bandColour(vrAmmoReserveBand(config, ammo));

      std::string clipText    = std::to_string(clip) + "/" + std::to_string(capacity);
      std::string reserveText = std::to_string(std::max(ammo.reserve, 0));

      float x0 = left;
      float x1 = right;

      if (font) {
        float capitals = std::max(font->metrics.glyph('8').ascent, 1.0f);
        float scale = text / capitals;
        float gap   = HealthLabelGap * light + 2.0f;

        if (config.ammoStyle == VrAmmoStyle::Numbers) {
          // "2/6 | 48": the clip, a short bar between, the rounds left
          float clipWidth = VrPaintList::measureText(*font, clipText, scale);
          list.drawText(*font, clipText, left, base, scale, clipColour);
          float bar = left + clipWidth + gap;
          list.fillRect(bar, base - text, bar + OwnTick, base, hud.faded(0.5f));
          list.drawText(*font, reserveText, bar + OwnTick + gap, base, scale, reserveColour);
          return;
        }

        // Places as wide as the largest numbers of this clip, so that the
        // frame does not move while firing
        std::string digits(std::to_string(capacity).size(), '8');
        float clipSlot    = VrPaintList::measureText(*font, digits + "/" + digits, scale);
        float reserveSlot = VrPaintList::measureText(*font,
          std::string(std::max<size_t>(reserveText.size(), 2), '8'), scale);

        list.drawText(*font, clipText, left, base, scale, clipColour);
        float reserveWidth = VrPaintList::measureText(*font, reserveText, scale);
        list.drawText(*font, reserveText, right - reserveWidth, base, scale, reserveColour);

        x0 = left + clipSlot + gap;
        x1 = right - reserveSlot - gap;
      } else if (config.ammoStyle == VrAmmoStyle::Numbers) {
        return;
      }

      if (config.ammoStyle == VrAmmoStyle::Rounds) {
        // A standing cartridge per round, the spent ones as outlines; a large
        // clip shows ten, each a tenth of it, and any rounds left fill one
        bool each = capacity <= MaxRoundSlots;
        int32_t count  = each ? capacity : LargeClipAreas;
        int32_t loaded = each ? clip : (clip * LargeClipAreas + capacity - 1) / capacity;
        float height = 1.5f * text;
        float bottom = base - 0.5f * text + 0.5f * height;
        float slot   = (x1 - x0) / float(count);
        float width  = std::min(0.62f * slot, 0.34f * height);

        if (width < 2.0f)
          return;

        VrColour spent = clipColour.faded(0.6f);

        for (int32_t i = 0; i < count; i++) {
          float x = x0 + slot * (float(i) + 0.5f);
          bool full = i < loaded;
          drawCartridge(list, x, bottom, width, height, full ? clipColour : spent, full);
        }

        return;
      }

      // The frame around the numbers' middle, a little taller than they are
      float frameHeight = 1.35f * text;
      float y0 = base - 0.5f * text - 0.5f * frameHeight;
      float y1 = y0 + frameHeight;
      float f  = AmmoFrameLine;

      if (x1 - x0 < 4.0f * f + 8.0f)
        return;

      VrColour line = clipColour.faded(0.85f);

      // Top and bottom across the whole width, the sides between them
      list.fillRect(x0, y0, x1, y0 + f, line);
      list.fillRect(x0, y1 - f, x1, y1, line);
      list.fillRect(x0, y0 + f, x0 + f, y1 - f, line);
      list.fillRect(x1 - f, y0 + f, x1, y1 - f, line);

      // Inside: areas between dividers that reach the frame
      float i0 = x0 + f;
      float i1 = x1 - f;
      float t0 = y0 + f;
      float t1 = y1 - f;
      bool  each = capacity <= MaxRoundSlots;
      int32_t areas = each ? capacity : LargeClipAreas;
      float slot = (i1 - i0) / float(areas);
      float d    = std::min(AmmoDivider, 0.4f * slot);
      float filled = i0 + (i1 - i0) * float(clip) / float(capacity);
      VrColour fill = clipColour.faded(std::clamp(config.ammoFill, 0.0f, 1.0f));

      for (int32_t i = 0; i < areas; i++) {
        float a = i0 + slot * float(i) + (i > 0 ? 0.5f * d : 0.0f);
        float b = i0 + slot * float(i + 1) - (i + 1 < areas ? 0.5f * d : 0.0f);

        if (i > 0)
          list.fillRect(a - d, t0, a, t1, line);

        // A loaded round fills its area; a large clip fills up to its share
        float end = each ? (i < clip ? b : a) : std::min(b, filled);

        if (end > a)
          list.fillRect(a, t0, end, t1, fill);
      }
    }

    // Own marks, only without the game's strip, in its look
    const char* const Labels[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    constexpr float CardinalCapFull = 32.0f;   // at the full strip height
    constexpr float OrdinalCapFull  = 24.0f;

    float wrap(float angle) {
      angle = std::fmod(angle + Pi, TwoPi);

      if (angle < 0.0f)
        angle += TwoPi;

      return angle - Pi;
    }

    // Fades towards the strip's ends, as the game's compass window does
    float edgeFade(float x, float width) {
      float t = std::fabs(x - 0.5f * width) / (0.5f * width);
      return std::clamp(1.0f - t * t * t, 0.0f, 1.0f);
    }

    // Pixels of the image per texel of the strip across, for the span
    float stripScale(const VrCompassConfig& config, float width) {
      return width / (std::max(config.span, 1.0f) / 360.0f * StripTexels);
    }

    // Pixels per texel up and down: as across, but never into the markers' row,
    // and flattened by the strip's height setting
    // (from the reference width: a wider image keeps the strip's height)
    float stripRowScale(const VrCompassConfig& config, float width) {
      float across = stripScale(config, std::min(width, float(VrCompassImage::ReferenceWidth)));
      return std::clamp(config.stripHeight, 0.5f, 1.0f)
        * std::min(across, (MarkerRowTop - StripY - 4.0f) / (StripBottom - StripTop));
    }

    // The markers' row: below the strip, as far from it as at the full height,
    // and as high as the marker size gives
    float markerRowTop(const VrCompassConfig& config, float width) {
      float full = (MarkerRowTop - StripY - 4.0f) / (StripBottom - StripTop);
      float k    = std::min(stripScale(config, std::min(width, float(VrCompassImage::ReferenceWidth))), full);
      return MarkerRowTop - (StripBottom - StripTop) * (k - stripRowScale(config, width));
    }

    float markerRowHeight(const VrCompassConfig& config) {
      return std::clamp(config.markerSize, 0.5f, 1.5f) * (MarkerRowEnd - MarkerRowTop);
    }

    void paintGameStrip(VrPaintList& list, const VrCompassConfig& config, float heading,
        const VrColour& colour, const VrImage& strip) {
      float width = float(list.width());
      float k     = stripScale(config, width);
      float top   = StripY;
      float bottom = StripY + (StripBottom - StripTop) * stripRowScale(config, width);
      float v0    = StripTop / StripRows;
      float v1    = StripBottom / StripRows;

      // In pieces, each faded for its place and split where the strip wraps
      constexpr uint32_t Pieces = 48;
      float centreU = heading / TwoPi;

      for (uint32_t i = 0; i < Pieces; i++) {
        float x0 = width * float(i) / float(Pieces);
        float x1 = width * float(i + 1) / float(Pieces);
        VrColour c = colour.faded(edgeFade(0.5f * (x0 + x1), width));

        float u0 = centreU + (x0 - 0.5f * width) / k / StripTexels;
        float u1 = centreU + (x1 - 0.5f * width) / k / StripTexels;
        float base = std::floor(u0);
        u0 -= base;
        u1 -= base;

        if (u1 <= 1.0f) {
          list.drawImage(strip, VrPaintImageUse::Shape, x0, top, x1, bottom, u0, v0, u1, v1, c);
        } else {
          float xs = x0 + (x1 - x0) * (1.0f - u0) / (u1 - u0);
          list.drawImage(strip, VrPaintImageUse::Shape, x0, top, xs, bottom, u0, v0, 1.0f, v1, c);
          list.drawImage(strip, VrPaintImageUse::Shape, xs, top, x1, bottom, 0.0f, v0, u1 - 1.0f, v1, c);
        }
      }
    }

    // The strip drawn in the look of the game's HP meter: a thin line with tick
    // marks rising from it and the labels in it, lighter than the game's picture
    void paintOwnStrip(VrPaintList& list, const VrCompassConfig& config, float heading,
        const VrColour& colour, const VrPaintFont* font) {
      float width = float(list.width());
      float light = std::clamp(config.stripHeight, 0.5f, 1.0f);
      float line  = StripY + (StripLineRow - StripTop) * stripRowScale(config, width);
      float capitals = font ? std::max(font->metrics.glyph('A').ascent, 1.0f) : 1.0f;
      float CardinalCap = CardinalCapFull * light;
      float OrdinalCap  = OrdinalCapFull * light;
      float rise        = OwnTickRise * light;

      // Each 15 degree step: its label or dot, and the line to the next step,
      // broken around labels as on the game's strip
      struct Step { float x; float gap; };
      float half = 0.5f * std::max(config.span, 1.0f) * Pi / 180.0f;
      float stepAngle = TwoPi / 24.0f;
      int32_t first = int32_t(std::floor((heading - half) / stepAngle)) - 1;
      int32_t last  = int32_t(std::ceil((heading + half) / stepAngle)) + 1;
      float pixelsPerRadian = 0.5f * width / half;

      auto stepOf = [&] (int32_t n) {
        Step step = { 0.5f * width + (float(n) * stepAngle - heading) * pixelsPerRadian, 0.0f };
        int32_t m = ((n % 24) + 24) % 24;
        uint32_t index = uint32_t(m / 3);

        if (m % 3 == 0 && font) {
          float scale = (index % 2 == 0 ? CardinalCap : OrdinalCap) / capitals;
          step.gap = 0.5f * VrPaintList::measureText(*font, Labels[index], scale) + 6.0f;
        }

        return step;
      };

      for (int32_t n = first; n <= last; n++) {
        Step step = stepOf(n);
        Step next = stepOf(n + 1);

        // The line to the next step, in pieces for the fade
        float x0 = std::max(step.x + step.gap, 0.0f);
        float x1 = std::min(next.x - next.gap, width);

        for (float x = x0; x < x1; x += 12.0f) {
          float xe   = std::min(x + 12.0f, x1);
          float fade = edgeFade(0.5f * (x + xe), width);
          list.fillRect(x, line - 0.5f * OwnGlow, xe, line + 0.5f * OwnGlow, colour.faded(0.15f * fade));
          list.fillRect(x, line - 0.5f * OwnLine, xe, line + 0.5f * OwnLine, colour.faded(0.9f * fade));
        }

        // Short ticks every 5 degrees between the steps, as dense as the HP meter's
        for (int32_t third = 1; third <= 2; third++) {
          float xm = step.x + (next.x - step.x) * float(third) / 3.0f;

          if (xm > x0 && xm < x1)
            list.fillRect(xm - 0.5f * OwnTick, line - 0.6f * rise, xm + 0.5f * OwnTick, line,
              colour.faded(0.8f * edgeFade(xm, width)));
        }

        if (step.x < 0.0f || step.x > width)
          continue;

        float fade = edgeFade(step.x, width);
        int32_t m = ((n % 24) + 24) % 24;

        if (step.gap == 0.0f) {
          // A tick mark rising from the line, as on the HP meter
          float h = m % 3 == 0 ? 1.4f * rise : rise;
          list.fillRect(step.x - 0.5f * OwnTick, line - h, step.x + 0.5f * OwnTick, line, colour.faded(fade));
          continue;
        }

        uint32_t index = uint32_t(m / 3);
        float cap   = index % 2 == 0 ? CardinalCap : OrdinalCap;
        float scale = cap / capitals;
        const std::string label = Labels[index];
        float textWidth = VrPaintList::measureText(*font, label, scale);
        list.drawText(*font, label, step.x - 0.5f * textWidth, line + 0.5f * cap, scale, colour.faded(fade));
      }
    }

  }


  float vrCompassBearing(const VrVector3& from, const VrVector3& to) {
    float dx = to.x - from.x;
    float dy = to.y - from.y;

    if (dx == 0.0f && dy == 0.0f)
      return 0.0f;

    float bearing = std::atan2(dx, dy);
    return bearing < 0.0f ? bearing + TwoPi : bearing;
  }


  int32_t vrCompassMetres(const VrVector3& from, const VrVector3& to) {
    constexpr float UnitsPerMetre = 70.0f;
    float dx = to.x - from.x;
    float dy = to.y - from.y;
    float metres = std::sqrt(dx * dx + dy * dy) / UnitsPerMetre;
    return std::isfinite(metres) ? int32_t(std::min(metres, 1.0e6f) + 0.5f) : -1;
  }


  int32_t vrCompassDistanceStep(int32_t metres) {
    if (metres < 100)
      return metres;
    if (metres < 1000)
      return (metres + 5) / 10 * 10;
    return (metres + 50) / 100 * 100;
  }


  float vrFriendFigureWidth(float height) {
    return 0.9f * height;
  }


  void vrPaintFriendFigure(VrPaintList& list, float cx, float top, float height, const VrColour& colour,
      const VrPaintFont* font, char initial) {
    // The head: a disc; below it after a small gap the shoulders and upper
    // body, round at the shoulders and square at the bottom
    float head = 0.19f * height;
    list.fillSector(cx, top + head, 0.0f, head, 0.0f, FullTurn, colour);

    float half     = 0.5f * vrFriendFigureWidth(height);
    float bodyTop  = top + 2.0f * head + 0.06f * height;
    float bottom   = top + height;
    float shoulder = 0.3f * height;
    list.fillRoundedRect(cx - half, bodyTop, cx + half, bottom, shoulder, colour);
    list.fillRect(cx - half, std::max(bodyTop + shoulder, 0.5f * (bodyTop + bottom)), cx + half, bottom, colour);

    // The initial cut out of the body: dark, so that it reads on the colour
    if (font && initial) {
      std::string text(1, initial);
      float capitals  = std::max(font->metrics.glyph('A').ascent, 1.0f);
      float cap       = 0.3f * height;
      float textScale = cap / capitals;
      float textWidth = VrPaintList::measureText(*font, text, textScale);
      VrColour dark   = { 0.04f, 0.06f, 0.04f, colour.a };
      list.drawText(*font, text, cx - 0.5f * textWidth, 0.5f * (bodyTop + bottom) + 0.5f * cap, textScale, dark);
    }
  }


  std::string vrCompassDistanceText(int32_t metres) {
    char text[24];

    if (metres < 0)
      return std::string();

    if (metres < 1000)
      std::snprintf(text, sizeof(text), "%dm", int(metres));
    else
      std::snprintf(text, sizeof(text), "%d.%dkm", int((metres + 50) / 1000), int((metres + 50) % 1000 / 100));
    return text;
  }


  float vrCompassOffset(float bearing, float heading) {
    return wrap(bearing - heading);
  }


  float vrCompassX(const VrCompassConfig& config, float offset, float width, bool& clamped) {
    float half = 0.5f * std::max(config.span, 1.0f) * Pi / 180.0f;
    clamped = std::fabs(offset) > half;

    float t = std::clamp(offset / half, -1.0f, 1.0f);
    return 0.5f * width * (1.0f + t);
  }


  void vrPaintCompass(VrPaintList& list, const VrCompassConfig& config, float heading,
      const std::vector<VrCompassMarker>& markers, const VrColour& colour, const VrPaintFont* font,
      const VrCompassPictures& pictures, const VrHealthState& health, const VrAmmoState& ammo,
      const VrCompassExtras& extras) {
    float width  = float(list.width());
    float height = float(list.height());

    list.clear();

    // The active quest's title and objective in the left column, a little
    // below the ammo counter's row and clear of the right column; both lines
    // in the same font, size and colour
    if (config.questText && font && !extras.questTitle.empty()) {
      float size     = std::clamp(config.questTextSize, 0.5f, 1.5f);
      float capitals = std::max(font->metrics.glyph('A').ascent, 1.0f);
      float scale      = QuestTextCap * size / capitals;
      float group      = std::clamp(config.healthWidth, 0.1f, 1.0f) * width;
      float columnLeft = config.healthAlign == VrHealthAlign::Right
        ? width - EdgeSpace - group : 0.5f * (width - group);
      float room       = columnLeft - 3.0f * EdgeSpace;
      float base       = meterRowTop(config, width) + QuestGap + QuestTextCap * size;
      std::string title = vrCompassEllipsize(extras.questTitle, room, [&] (const std::string& t) {
        return VrPaintList::measureText(*font, t, scale);
      });
      list.drawText(*font, title, EdgeSpace, base, scale, colour);

      if (!extras.questObjective.empty()) {
        std::string objective = vrCompassEllipsize(extras.questObjective, room, [&] (const std::string& t) {
          return VrPaintList::measureText(*font, t, scale);
        });
        base += QuestLine * QuestTextCap * size;
        list.drawText(*font, objective, EdgeSpace, std::min(base, height - 3.0f), scale, colour);
      }
    }

    // The right column: health, and below it a smaller row with the action
    // points on the left half and the radiation on the right; each keeps its
    // place when the other is not shown
    bool healthShown = config.health && health.known;
    bool apShown     = config.actionPoints && extras.actionPoints.known;
    bool radShown    = config.radiation && extras.radiation.known;
    const char* labels[] = { "HP" };

    MeterColumn column = meterColumn(config, width, font, labels, 1);

    if (healthShown)
      paintHealth(list, config, font, pictures.healthBar, health, column);

    if (apShown) {
      paintMeterRow(list, config, font, meterHalf(column, font, "AP", false), meterRowTop(config, width), "AP",
        extras.actionPoints.fraction, rgb(config.actionPointsColour).faded(std::clamp(extras.actionPoints.glow, 0.0f, 1.0f)),
        nullptr, 0);
    }

    if (radShown) {
      // Ticks at the stages of radiation sickness: minor, advanced, critical, deadly
      static const float Stages[] = { 0.2f, 0.4f, 0.6f, 0.8f };
      paintMeterRow(list, config, font, meterHalf(column, font, "RAD", true), meterRowTop(config, width), "RAD",
        extras.radiation.fraction, rgb(config.radiationColour).faded(std::clamp(extras.radiation.glow, 0.0f, 1.0f)),
        Stages, 4);
    }

    if (config.ammo && ammo.known && ammo.capacity > 0)
      paintAmmo(list, config, font, colour, ammo);

    if (!config.enabled)
      return;

    // The markers keep out of the health bar's row
    height = std::min(height, healthRowTop(config, width) - 6.0f);

    // A dark band behind the strip, round at its ends
    if (config.backdrop && config.backdropOpacity > 0.0f) {
      float bandBottom = StripY + (StripBottom - StripTop) * stripRowScale(config, width);
      list.fillRoundedRect(0.0f, StripY, width, bandBottom, 0.5f * (bandBottom - StripY),
        { 0.0f, 0.0f, 0.0f, config.backdropOpacity });
    }

    if (pictures.strip && config.gameStrip)
      paintGameStrip(list, config, heading, colour, *pictures.strip);
    else
      paintOwnStrip(list, config, heading, colour, font);

    // Markers: friends first, so that the quest's arrow is drawn over them
    VrColour friendColour = {
      float((config.friendColour >> 16) & 0xFF) / 255.0f,
      float((config.friendColour >> 8) & 0xFF) / 255.0f,
      float(config.friendColour & 0xFF) / 255.0f, 1.0f };

    static const VrCompassMarkerKind DrawOrder[] = {
      VrCompassMarkerKind::Neutral, VrCompassMarkerKind::Hostile,
      VrCompassMarkerKind::Friend, VrCompassMarkerKind::Custom, VrCompassMarkerKind::Quest };

    float rowHeight = markerRowHeight(config);
    float gap       = config.backdrop ? config.markerGap : config.markerGapNoBackdrop;
    float rowTop    = markerRowTop(config, width) + gap;
    float rowEnd    = rowTop + rowHeight;
    float capitals  = font ? std::max(font->metrics.glyph('A').ascent, 1.0f) : 1.0f;

    for (VrCompassMarkerKind kind : DrawOrder) {
      for (const VrCompassMarker& marker : markers) {
        if (marker.kind != kind)
          continue;

        bool  clamped = false;
        float x = vrCompassX(config, vrCompassOffset(marker.bearing, heading), width, clamped);
        x = std::clamp(x, EdgeSpace, width - EdgeSpace);
        float alpha = clamped ? HeldAlpha : 1.0f;

        // Actors: small dots in the middle of the row, only inside the span
        if (kind == VrCompassMarkerKind::Hostile || kind == VrCompassMarkerKind::Neutral) {
          if (clamped)
            continue;

          VrColour c = rgb(kind == VrCompassMarkerKind::Hostile ? config.hostileColour : config.neutralColour);
          float r  = std::clamp(config.actorDotSize, 0.3f, 3.0f) * DotRadius * std::clamp(config.markerSize, 0.5f, 1.5f);
          float cy = rowTop + 0.5f * rowHeight;
          list.fillRoundedRect(x - r, cy - r, x + r, cy + r, r, c);
          continue;
        }

        if (kind == VrCompassMarkerKind::Friend) {
          // A small person with the friend's initial, their health as a
          // thin bar right under it and their distance beside it, as far
          // from it as the quest's distance is from its arrow
          VrColour c  = friendColour.faded(alpha);
          float fig   = FriendFigure * rowHeight;
          float figTop = rowTop + 0.5f * (rowHeight - fig);
          float cy    = rowTop + 0.5f * rowHeight;
          float r     = 0.5f * vrFriendFigureWidth(fig);
          vrPaintFriendFigure(list, x, figTop, fig, c, font, marker.initial);

          if (font && config.friendDistance && marker.metres >= 0) {
            std::string text = vrCompassDistanceText(marker.metres);
            float size       = std::clamp(config.markerSize, 0.5f, 1.5f) * std::clamp(config.markerDistanceSize, 0.5f, 3.0f);
            float textScale  = 17.0f * size / capitals;
            float textWidth  = VrPaintList::measureText(*font, text, textScale);
            float space      = r + DistanceSpace * rowHeight + 3.0f;
            float left       = x + space;

            // On the other side when it would leave the image
            if (left + textWidth > width - 2.0f)
              left = std::max(x - space - textWidth, 0.0f);

            float base = cy + 0.5f * 17.0f * size;
            list.drawText(*font, text, left, std::min(base, height - 1.0f), textScale, c);
          }

          // Their health: a thin bar as wide as the person, right under it
          if (marker.health >= 0.0f) {
            VrColour hc = rgb(marker.health < config.healthCritical ? config.healthCriticalColour
              : marker.health < config.healthLow ? config.healthLowColour : config.healthColour, alpha);
            float barTop   = std::min(figTop + fig + FriendBarGap * rowHeight, height - 4.0f);
            float thick    = std::max(FriendBarThick * rowHeight, 2.0f);
            list.fillRect(x - r, barTop, x + r, barTop + thick, hc.faded(0.3f));
            list.fillRect(x - r, barTop, x - r + 2.0f * r * std::clamp(marker.health, 0.0f, 1.0f),
              barTop + thick, hc);
          }

          continue;
        }

        const VrImage* picture = kind == VrCompassMarkerKind::Quest ? pictures.quest : pictures.custom;
        VrColour c = colour.faded(alpha);

        if (picture) {
          // The quest's arrow may be larger; it grows upwards, clear of the
          // health bar's row, but not above the image
          float size  = kind == VrCompassMarkerKind::Quest ? std::clamp(config.questScale, 0.5f, 2.0f) : 1.0f;
          float scale = size * rowHeight / (MarkerBottom - MarkerTop);
          float left = x - MarkerCentreX * scale;
          // Kept inside the image: a large arrow moved down grows upwards
          float tip  = std::max(std::min(rowTop, height - 2.0f - size * rowHeight), 0.0f);
          float top  = tip - MarkerTop * scale;
          list.drawImage(*picture, VrPaintImageUse::Shape, left, top,
            left + MarkerSize * scale, top + MarkerSize * scale, 0.0f, 0.0f, 1.0f, 1.0f, c);
        } else {
          // The game's arrow: a pentagon pointing up, filled or hollow
          float h = (kind == VrCompassMarkerKind::Quest ? std::clamp(config.questScale, 0.5f, 2.0f) : 1.0f) * rowHeight;
          float w = 0.33f * h;
          float t = std::max(std::min(rowTop, height - 2.0f - h), 0.0f);
          const float arrow[] = {
            x, t,  x + w, t + 0.45f * h,  x + w, t + h,
            x - w, t + h,  x - w, t + 0.45f * h };

          if (kind == VrCompassMarkerKind::Quest)
            list.fillPolygon(arrow, 5, c);
          else
            list.strokePolygon(arrow, 5, 3.0f, c);
        }

        // The distance, small beside the marker, on the side away from the
        // nearer end of the strip so that it stays in the image
        if (font && config.markerDistance && marker.metres >= 0) {
          std::string text = vrCompassDistanceText(marker.metres);
          float size      = std::clamp(config.markerSize, 0.5f, 1.5f) * std::clamp(config.markerDistanceSize, 0.5f, 3.0f);
          float textScale = 17.0f * size / capitals;
          float textWidth = VrPaintList::measureText(*font, text, textScale);
          // Clear of the arrow, about half the row's height wide
          float space     = 0.45f * rowHeight * (kind == VrCompassMarkerKind::Quest ? std::clamp(config.questScale, 0.5f, 2.0f) : 1.0f) + 3.0f;
          float left      = x + space;

          if (left + textWidth > width - 2.0f)
            left = std::max(x - space - textWidth, 0.0f);

          float base = rowTop + 0.5f * rowHeight + 0.5f * 17.0f * size;
          list.drawText(*font, text, left, std::min(base, height - 1.0f), textScale, c);

          // Another level: a small triangle after the distance, or before
          // it when the distance stands on the left of the marker
          if (marker.level != 0) {
            float t  = 13.0f * size;
            float tx = left > x ? left + textWidth + 3.0f + 0.5f * t : left - 3.0f - 0.5f * t;
            paintLevelTriangle(list, tx, std::min(base, height - 1.0f) - 0.5f * 17.0f * size, t, marker.level, c);
          }
        } else if (marker.level != 0) {
          float size = std::clamp(config.markerSize, 0.5f, 1.5f);
          float t    = 13.0f * size;
          float tx   = std::min(x + 0.45f * rowHeight + 3.0f + 0.5f * t, width - 0.5f * t - 1.0f);
          paintLevelTriangle(list, tx, rowTop + 0.5f * rowHeight, t, marker.level, c);
        }
      }
    }

  }


  void vrPaintQuestMarker(VrPaintList& list, const VrImage* arrow, const VrPaintFont* font,
      const VrColour& colour, int32_t metres, int32_t level) {
    constexpr float W = float(VrQuestMarkerImage::Width);
    constexpr float H = float(VrQuestMarkerImage::Height);
    // The arrow in the lower part, its tip at the bottom; the text above
    constexpr float ArrowHeight = 140.0f;
    constexpr float TextCapitals = 40.0f;
    constexpr float Triangle    = 34.0f;

    list.clear();

    float tip = H - 3.0f;
    float cx  = 0.5f * W;

    if (arrow) {
      // The picture turned upside down: its tip, at MarkerTop, comes to the bottom
      float scale = ArrowHeight / (MarkerBottom - MarkerTop);
      float left  = cx - MarkerCentreX * scale;
      float top   = tip - (MarkerSize - MarkerTop) * scale;
      list.drawImage(*arrow, VrPaintImageUse::Shape, left, top,
        left + MarkerSize * scale, top + MarkerSize * scale, 0.0f, 1.0f, 1.0f, 0.0f, colour);
    } else {
      // The game's arrow drawn: a pentagon pointing down
      float h = ArrowHeight;
      float w = 0.33f * h;
      float t = tip - h;
      const float shape[] = {
        cx - w, t,  cx + w, t,  cx + w, t + 0.55f * h,
        cx, tip,  cx - w, t + 0.55f * h };
      list.fillPolygon(shape, 5, colour);
    }

    float base = H - 3.0f - ArrowHeight - 18.0f;
    std::string text = font ? vrCompassDistanceText(metres) : std::string();
    float textWidth = 0.0f;
    float scale = 1.0f;

    if (!text.empty()) {
      float capitals = std::max(font->metrics.glyph('A').ascent, 1.0f);
      scale     = TextCapitals / capitals;
      textWidth = VrPaintList::measureText(*font, text, scale);

      float room = W - 8.0f - (level != 0 ? Triangle + 8.0f : 0.0f);

      if (textWidth > room) {
        scale    *= room / textWidth;
        textWidth = room;
      }
    }

    float total = textWidth + (level != 0 ? Triangle + (text.empty() ? 0.0f : 8.0f) : 0.0f);
    float left  = 0.5f * (W - total);

    if (level != 0) {
      paintLevelTriangle(list, left + 0.5f * Triangle, base - 0.5f * TextCapitals, Triangle, level, colour);
      left += Triangle + 8.0f;
    }

    if (!text.empty())
      list.drawText(*font, text, left, base, scale, colour);
  }


  bool vrParseAmmoStyle(const std::string& name, VrAmmoStyle& style) {
    if (name == "rounds" || name == "Rounds")      { style = VrAmmoStyle::Rounds;  return true; }
    if (name == "frame" || name == "Frame" || name == "bars" || name == "Bars")
                                                   { style = VrAmmoStyle::Frame;   return true; }
    if (name == "numbers" || name == "Numbers")    { style = VrAmmoStyle::Numbers; return true; }
    return false;
  }


  const char* vrAmmoStyleName(VrAmmoStyle style) {
    switch (style) {
      case VrAmmoStyle::Frame:   return "frame";
      case VrAmmoStyle::Numbers: return "numbers";
      default:                   return "rounds";
    }
  }


  bool vrSetCompassValue(VrCompassConfig& config, const std::string& name, const std::string& value) {
    auto number = [&] (float low, float high, float& out) {
      char* end = nullptr;
      float v = std::strtof(value.c_str(), &end);

      if (value.empty() || !end || *end != '\0' || !std::isfinite(v) || v < low || v > high)
        return false;

      out = v;
      return true;
    };

    // Degrees, or "auto" for a share of the field of view (stored as 0)
    auto degrees = [&] (float low, float high, float& out) {
      if (value == "auto") {
        out = 0.0f;
        return true;
      }

      float v = 0.0f;

      if (!number(low, high, v))
        return false;

      out = v == 0.0f ? 0.01f : v;
      return true;
    };

    VrCompassConfig c = config;
    bool ok = false;

    if (name == "width")         ok = number(0.05f, 1.0f, c.widthShare);
    else if (name == "top")      ok = number(-1.0f, 1.0f, c.topShare);
    else if (name == "angle")    ok = degrees(10.0f, 120.0f, c.angle);
    else if (name == "topdeg")   ok = degrees(-60.0f, 80.0f, c.top);
    else if (name == "distance") ok = number(0.3f, 10.0f, c.distance);
    else if (name == "span")     ok = number(30.0f, 360.0f, c.span);
    else if (name == "opacity")  ok = number(0.0f, 1.0f, c.backdropOpacity);
    else if (name == "gap")      ok = number(-40.0f, 14.0f, c.markerGap);
    else if (name == "gapnoband") ok = number(-40.0f, 14.0f, c.markerGapNoBackdrop);
    else if (name == "quest")    ok = number(0.5f, 2.0f, c.questScale);
    else if (name == "stripheight") ok = number(0.5f, 1.0f, c.stripHeight);
    else if (name == "markersize")  ok = number(0.5f, 1.5f, c.markerSize);
    else if (name == "distancesize")   ok = number(0.5f, 3.0f, c.markerDistanceSize);
    else if (name == "ammolow")        ok = number(0.0f, 1.0f, c.ammoLow);
    else if (name == "ammoreservelow") ok = number(0.0f, 10.0f, c.ammoReserveLow);
    else if (name == "ammowidth")      ok = number(0.1f, 1.0f, c.ammoWidth);
    else if (name == "ammofill")       ok = number(0.0f, 1.0f, c.ammoFill);
    else if (name == "ammostyle") {
      ok = vrParseAmmoStyle(value, c.ammoStyle);
    }
    else if (name == "ammo") {
      ok = value == "on" || value == "off";
      c.ammo = value == "on";
    }
    else if (name == "healthecg" || name == "healthecgscroll") {
      ok = value == "on" || value == "off";
      (name == "healthecg" ? c.healthEcg : c.healthEcgScroll) = value == "on";
    }
    else if (name == "healthecgbeat")   ok = number(0.05f, 1.0f, c.healthEcgBeat);
    else if (name == "healthecgperiod") ok = number(0.2f, 10.0f, c.healthEcgPeriod);
    else if (name == "healthpicture") {
      ok = value == "on" || value == "off";
      c.healthPicture = value == "on";
    }
    else if (name == "gamestrip") {
      ok = value == "on" || value == "off";
      c.gameStrip = value == "on";
    }
    else if (name == "markerdistance") {
      ok = value == "on" || value == "off";
      c.markerDistance = value == "on";
    }
    else if (name == "actors") {
      ok = value == "on" || value == "off";
      c.actors = value == "on";
    }
    else if (name == "actorrange")     ok = number(5.0f, 500.0f, c.actorRange);
    else if (name == "actordot")       ok = number(0.3f, 3.0f, c.actorDotSize);
    else if (name == "frienddistance") {
      ok = value == "on" || value == "off";
      c.friendDistance = value == "on";
    }
    else if (name == "questtext") {
      ok = value == "on" || value == "off";
      c.questText = value == "on";
    }
    else if (name == "questtextsize")  ok = number(0.5f, 1.5f, c.questTextSize);
    else if (name == "level")          ok = number(0.0f, 100.0f, c.levelMetres);
    else if (name == "rad") {
      ok = value == "on" || value == "off";
      c.radiation = value == "on";
    }
    else if (name == "radflash")       ok = number(0.0f, 10.0f, c.radiationFlash);
    else if (name == "ap") {
      ok = value == "on" || value == "off";
      c.actionPoints = value == "on";
    }
    else if (name == "healthwidth")    ok = number(0.1f, 1.0f, c.healthWidth);
    else if (name == "healthlow")      ok = number(0.0f, 1.0f, c.healthLow);
    else if (name == "healthcritical") ok = number(0.0f, 1.0f, c.healthCritical);
    else if (name == "pulseperiod")    ok = number(0.2f, 10.0f, c.healthPulsePeriod);
    else if (name == "pulsebeat")      ok = number(0.0f, 5.0f, c.healthPulseBeat);
    else if (name == "pulsegap")       ok = number(0.0f, 5.0f, c.healthPulseGap);
    else if (name == "healthalign") {
      ok = value == "centre" || value == "center" || value == "right";
      c.healthAlign = value == "right" ? VrHealthAlign::Right : VrHealthAlign::Centre;
    } else if (name == "backdrop" || name == "compass" || name == "health" || name == "pulse") {
      ok = value == "on" || value == "off";
      bool on = value == "on";
      (name == "backdrop" ? c.backdrop : name == "compass" ? c.enabled : name == "health" ? c.health : c.healthPulse) = on;
    }

    if (ok)
      config = c;

    return ok;
  }


  std::string vrDescribeCompass(const VrCompassConfig& c) {
    char text[1200];
    auto deg = [] (float v, char* out, size_t size) {
      if (v == 0.0f)
        std::snprintf(out, size, "auto");
      else
        std::snprintf(out, size, "%g", v);
    };
    char angle[16];
    char top[16];
    deg(c.angle, angle, sizeof(angle));
    deg(c.top, top, sizeof(top));
    std::snprintf(text, sizeof(text),
      "width=%g top=%g angle=%s topdeg=%s distance=%g span=%g backdrop=%s opacity=%g gap=%g gapnoband=%g quest=%g"
      " stripheight=%g markersize=%g gamestrip=%s markerdistance=%s distancesize=%g ammo=%s ammostyle=%s ammolow=%g ammoreservelow=%g ammowidth=%g ammofill=%g compass=%s health=%s healthpicture=%s healthecg=%s healthecgscroll=%s healthecgbeat=%g healthecgperiod=%g healthalign=%s healthwidth=%g healthlow=%g healthcritical=%g pulse=%s pulseperiod=%g pulsebeat=%g pulsegap=%g ap=%s rad=%s radflash=%g questtext=%s questtextsize=%g frienddistance=%s actors=%s actorrange=%g actordot=%g level=%g",
      c.widthShare, c.topShare, angle, top, c.distance, c.span, c.backdrop ? "on" : "off",
      c.backdropOpacity, c.markerGap, c.markerGapNoBackdrop, c.questScale,
      c.stripHeight, c.markerSize, c.gameStrip ? "on" : "off", c.markerDistance ? "on" : "off", c.markerDistanceSize,
      c.ammo ? "on" : "off", vrAmmoStyleName(c.ammoStyle), c.ammoLow, c.ammoReserveLow, c.ammoWidth, c.ammoFill,
      c.enabled ? "on" : "off", c.health ? "on" : "off", c.healthPicture ? "on" : "off",
      c.healthEcg ? "on" : "off", c.healthEcgScroll ? "on" : "off", c.healthEcgBeat, c.healthEcgPeriod, c.healthAlign == VrHealthAlign::Right ? "right" : "centre",
      c.healthWidth, c.healthLow, c.healthCritical, c.healthPulse ? "on" : "off",
      c.healthPulsePeriod, c.healthPulseBeat, c.healthPulseGap, c.actionPoints ? "on" : "off",
      c.radiation ? "on" : "off", c.radiationFlash, c.questText ? "on" : "off", c.questTextSize,
      c.friendDistance ? "on" : "off", c.actors ? "on" : "off", c.actorRange, c.actorDotSize, c.levelMetres);
    return text;
  }


  uint32_t vrAmmoClipBand(const VrCompassConfig& config, const VrAmmoState& ammo) {
    if (ammo.clip <= 0)
      return 2;

    // At least one round low, so that a small clip warns before its last shot
    int32_t low = std::max(int32_t(std::lround(float(ammo.capacity) * std::clamp(config.ammoLow, 0.0f, 1.0f))), 1);

    if (!(ammo.clip <= low && ammo.capacity > 1))
      return 0;

    // Low with nothing left to reload: as urgent as empty
    return ammo.reserve <= 0 ? 2 : 1;
  }


  uint32_t vrAmmoReserveBand(const VrCompassConfig& config, const VrAmmoState& ammo) {
    if (ammo.reserve <= 0)
      return 2;

    return float(ammo.reserve) < float(std::max(ammo.capacity, 1)) * std::max(config.ammoReserveLow, 0.0f) ? 1 : 0;
  }


  VrColour vrHealthColour(const VrCompassConfig& config, float fraction) {
    if (fraction < config.healthCritical)
      return rgb(config.healthCriticalColour);

    if (fraction < config.healthLow)
      return rgb(config.healthLowColour);

    return rgb(config.healthColour);
  }


  float vrHealthPulse(const VrCompassConfig& config, float fraction, double seconds) {
    if (!config.healthPulse || !(fraction < config.healthCritical))
      return 1.0f;

    // Two short dark beats at the start of each period, like a heart
    double period = std::max(double(config.healthPulsePeriod), 0.2);
    double beat   = std::clamp(double(config.healthPulseBeat), 0.0, 0.5 * period);
    double gap    = std::clamp(double(config.healthPulseGap), 0.0, period - 2.0 * beat);
    double phase  = std::fmod(std::max(seconds, 0.0), period);
    double second = beat + gap;
    double t = phase < beat ? phase : phase >= second && phase < second + beat ? phase - second : -1.0;

    if (t < 0.0 || beat <= 0.0)
      return 1.0f;

    // Smoothly to the dark colour and back within the beat, in eighths, so
    // that the image is drawn again only a few times per beat
    float dark = 0.5f - 0.5f * float(std::cos(t / beat * 2.0 * 3.14159265358979));
    return 1.0f - std::round(dark * 8.0f) / 8.0f;
  }


  std::string vrCompassEllipsize(const std::string& text, float width,
      const std::function<float (const std::string&)>& measure) {
    if (text.empty() || measure(text) <= width)
      return text;

    // The longest start that fits with the dots, found by halving
    const std::string dots = "...";
    size_t low = 0;
    size_t high = text.size();

    while (low < high) {
      size_t mid = (low + high + 1) / 2;

      if (measure(text.substr(0, mid) + dots) <= width)
        low = mid;
      else
        high = mid - 1;
    }

    // After a whole word, if one ends in the last third of what fits
    size_t cut = low;
    size_t space = text.rfind(' ', low);

    if (space != std::string::npos && space > 0 && space * 3 >= low * 2)
      cut = space;

    while (cut > 0 && (text[cut - 1] == ' ' || text[cut - 1] == ',' || text[cut - 1] == '.'))
      cut--;

    return text.substr(0, cut) + dots;
  }


  float vrRadiationGlow(const VrCompassConfig& config, double sinceRise) {
    if (sinceRise < 0.0 || sinceRise >= double(config.radiationFlash))
      return 1.0f;

    // Dim first, so that a rise shows at once
    return std::fmod(sinceRise * 4.0, 1.0) < 0.5 ? 0.35f : 1.0f;
  }


  float vrEcgWave(float u) {
    auto bump = [u] (float centre, float width, float height) {
      float d = (u - centre) / width;
      return height * std::exp(-d * d);
    };
    return bump(0.18f, 0.035f, 0.18f) + bump(0.36f, 0.012f, -0.22f) + bump(0.40f, 0.014f, 1.0f)
         + bump(0.44f, 0.012f, -0.35f) + bump(0.66f, 0.05f, 0.28f);
  }


  float vrHealthEcg(const VrCompassConfig& config, float fraction, double seconds) {
    if (!config.healthEcg || !config.healthEcgScroll)
      return 0.0f;

    double period = fraction < config.healthCritical ? double(config.healthPulsePeriod)
      : fraction < config.healthLow ? 0.8 * double(config.healthEcgPeriod) : double(config.healthEcgPeriod);
    period = std::max(period, 0.2);
    double run = std::fmod(std::max(seconds, 0.0) / period, 1.0);
    return float(std::floor(run * 32.0) / 32.0);
  }


  VrCompassPlacement vrCompassPlace(const VrCompassConfig& config, const VrFov& fov) {
    constexpr float Degrees = 180.0f / 3.14159265f;
    float horizontal = (fov.angleRight - fov.angleLeft) * Degrees;
    float up = fov.angleUp * Degrees;

    VrCompassPlacement place;
    place.angle = config.angle > 0.0f ? config.angle
      : horizontal > 1.0f ? std::clamp(config.widthShare, 0.05f, 1.0f) * horizontal : 40.0f;

    float top = config.top != 0.0f ? config.top
      : up > 1.0f ? std::clamp(config.topShare, -1.0f, 1.0f) * up : 30.0f;

    // The strip's height as an angle, from its image's aspect; the top edge
    // is the strip's
    float height = place.angle * float(VrCompassImage::Height) / float(VrCompassImage::Width);
    place.elevation = top - 0.5f * height;
    return place;
  }


  VrPose vrCompassPose(const VrCompassConfig& config, const VrCompassPlacement& place) {
    float e = place.elevation * Pi / 180.0f;

    // The head looks along -Z with +Y up; the panel faces along its +Z,
    // tilted about X by the elevation to face the eye
    VrPose pose;
    pose.position    = { 0.0f, config.distance * std::sin(e), -config.distance * std::cos(e) };
    pose.orientation = vrQuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, e);
    return pose;
  }


  float vrCompassWidth(const VrCompassConfig& config, const VrCompassPlacement& place) {
    return 2.0f * config.distance * std::tan(0.5f * place.angle * Pi / 180.0f);
  }

}
