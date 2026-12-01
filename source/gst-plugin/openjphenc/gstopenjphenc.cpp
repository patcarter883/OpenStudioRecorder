/* GStreamer OpenJPH HTJ2K encoder
 *
 * Encodes raw video frames to HTJ2K (ITU-T T.814 / JPEG 2000 Part 15)
 * codestreams (image/x-jpc) using the OpenJPH library.
 *
 * This element exists because gst-plugins-bad only ships openjpegenc,
 * which is built on OpenJPEG and therefore can only produce classic
 * JPEG 2000 Part 1 codestreams. OpenJPH is (to date) the only practical
 * encoder for the high-throughput Part 15 variant.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <exception>

#include <gst/gst.h>
#include <gst/video/video.h>
#include <gst/video/gstvideoencoder.h>

#include <openjph/ojph_codestream.h>
#include <openjph/ojph_params.h>
#include <openjph/ojph_mem.h>
#include <openjph/ojph_file.h>
#include <openjph/ojph_defs.h>

GST_DEBUG_CATEGORY_STATIC (gst_openjph_enc_debug);
#define GST_CAT_DEFAULT gst_openjph_enc_debug

/* ------------------------------------------------------------------ */
/* Properties                                                          */
/* ------------------------------------------------------------------ */

enum
{
  PROP_0,
  PROP_REVERSIBLE,
  PROP_QSTEP,
  PROP_NUM_DECOMPOSITIONS,
  PROP_PROGRESSION_ORDER,
};

#define GST_TYPE_OPENJPH_PROGRESSION (gst_openjph_progression_get_type ())
static GType
gst_openjph_progression_get_type (void)
{
  static GType progression_type = 0;
  static const GEnumValue progressions[] = {
    {0, "LRCP - Layer, Resolution, Component, Position", "LRCP"},
    {1, "RLCP - Resolution, Layer, Component, Position", "RLCP"},
    {2, "RPCL - Resolution, Position, Component, Layer", "RPCL"},
    {3, "PCRL - Position, Component, Resolution, Layer", "PCRL"},
    {4, "CPRL - Component, Position, Resolution, Layer", "CPRL"},
    {0, NULL, NULL}
  };

  if (!progression_type)
    progression_type =
        g_enum_register_static ("GstOpenJphProgression", progressions);

  return progression_type;
}

/* ------------------------------------------------------------------ */
/* Format table                                                        */
/* ------------------------------------------------------------------ */

typedef struct
{
  GstVideoFormat format;
  guint n_components;
  guint bit_depth;
  ojph::point subsampling;      /* component downsampling factors */
  const gchar *sampling;        /* image/x-jpc sampling field     */
  const gchar *colorspace;      /* image/x-jpc colorspace field   */
} GstOpenJphFormatMap;

static const GstOpenJphFormatMap format_map[] = {
  {GST_VIDEO_FORMAT_Y42B, 3, 8, ojph::point (2, 1), "YCbCr-4:2:2", "sYUV"},
  {GST_VIDEO_FORMAT_I422_10LE, 3, 10, ojph::point (2, 1), "YCbCr-4:2:2", "sYUV"},
  {GST_VIDEO_FORMAT_I420, 3, 8, ojph::point (2, 2), "YCbCr-4:2:0", "sYUV"},
  {GST_VIDEO_FORMAT_I420_10LE, 3, 10, ojph::point (2, 2), "YCbCr-4:2:0",
      "sYUV"},
  {GST_VIDEO_FORMAT_Y444, 3, 8, ojph::point (1, 1), "YCbCr-4:4:4", "sYUV"},
  {GST_VIDEO_FORMAT_Y444_10LE, 3, 10, ojph::point (1, 1), "YCbCr-4:4:4",
      "sYUV"},
  {GST_VIDEO_FORMAT_GRAY8, 1, 8, ojph::point (1, 1), "GRAYSCALE", "GRAY"},
};

static const GstOpenJphFormatMap *
lookup_format (GstVideoFormat format)
{
  for (guint i = 0; i < G_N_ELEMENTS (format_map); i++)
    if (format_map[i].format == format)
      return &format_map[i];
  return NULL;
}

static const gchar *
progression_name (gint index)
{
  static const gchar *names[] = { "LRCP", "RLCP", "RPCL", "PCRL", "CPRL" };
  if (index < 0 || index >= (gint) G_N_ELEMENTS (names))
    return "LRCP";
  return names[index];
}

/* ------------------------------------------------------------------ */
/* Object                                                              */
/* ------------------------------------------------------------------ */

typedef struct _GstOpenJphEnc GstOpenJphEnc;
typedef struct _GstOpenJphEncClass GstOpenJphEncClass;

struct _GstOpenJphEnc
{
  GstVideoEncoder parent;

  gboolean reversible;
  gdouble qstep;
  guint num_decomps;
  gint progression;

  GstVideoCodecState *input_state;
  gboolean output_negotiated;

  const GstOpenJphFormatMap *fmt;
};

struct _GstOpenJphEncClass
{
  GstVideoEncoderClass parent_class;
};

#define GST_TYPE_OPENJPH_ENC (gst_openjph_enc_get_type ())
G_DEFINE_TYPE (GstOpenJphEnc, gst_openjph_enc, GST_TYPE_VIDEO_ENCODER);

static GstStaticPadTemplate sink_template = GST_STATIC_PAD_TEMPLATE ("sink",
    GST_PAD_SINK,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS ("video/x-raw, "
        "format = (string) { Y42B, I422_10LE, I420, I420_10LE, Y444, "
        "Y444_10LE, GRAY8 }, "
        "width = (int) [ 1, 2147483647 ], "
        "height = (int) [ 1, 2147483647 ], "
        "framerate = (fraction) [ 0/1, 2147483647/1 ]")
    );

static GstStaticPadTemplate src_template = GST_STATIC_PAD_TEMPLATE ("src",
    GST_PAD_SRC,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS ("image/x-jpc, "
        "width = (int) [ 1, 2147483647 ], "
        "height = (int) [ 1, 2147483647 ], "
        "framerate = (fraction) [ 0/1, 2147483647/1 ], "
        "num-components = (int) [ 1, 4 ], "
        "alignment = (string) frame, "
        "sampling = (string) { YCbCr-4:4:4, YCbCr-4:2:2, YCbCr-4:2:0, "
        "GRAYSCALE }, "
        "colorspace = (string) { sYUV, GRAY }")
    );

/* ------------------------------------------------------------------ */
/* Encode one frame                                                    */
/* ------------------------------------------------------------------ */

static GstBuffer *
gst_openjph_enc_encode_frame (GstOpenJphEnc * self, GstVideoFrame * frame)
{
  guint width = GST_VIDEO_FRAME_WIDTH (frame);
  guint height = GST_VIDEO_FRAME_HEIGHT (frame);
  guint n_comp = self->fmt->n_components;
  guint bit_depth = self->fmt->bit_depth;
  GstBuffer *outbuf = NULL;

  ojph::codestream codestream;
  ojph::mem_outfile outfile;

  try {
    ojph::param_siz siz = codestream.access_siz ();
    siz.set_image_extent (ojph::point (width, height));
    siz.set_num_components (n_comp);
    for (guint c = 0; c < n_comp; c++) {
      /* Component 0 is always full resolution; chroma is subsampled
       * relative to the reference grid. */
      ojph::point ds = (c == 0) ? ojph::point (1, 1) : self->fmt->subsampling;
      siz.set_component (c, ds, bit_depth, false);
    }

    ojph::param_cod cod = codestream.access_cod ();
    cod.set_num_decomposition (self->num_decomps);
    cod.set_block_dims (64, 64);
    cod.set_progression_order (progression_name (self->progression));
    /* input is already YCbCr; no RCT/ICT */
    cod.set_color_transform (false);
    cod.set_reversible (self->reversible);

    if (!self->reversible)
      codestream.access_qcd ().set_irrev_quant ((float) self->qstep);

    /* Feed one whole component at a time, matching GstVideoFrame planes. */
    codestream.set_planar (true);

    outfile.open (65536);
    codestream.write_headers (&outfile);

    ojph::ui32 next_comp = 0;
    ojph::line_buf *line = codestream.exchange (NULL, next_comp);

    for (guint c = 0; c < n_comp; c++) {
      guint cw = GST_VIDEO_FRAME_COMP_WIDTH (frame, c);
      guint ch = GST_VIDEO_FRAME_COMP_HEIGHT (frame, c);
      guint pstride = GST_VIDEO_FRAME_COMP_PSTRIDE (frame, c);
      gint stride = GST_VIDEO_FRAME_COMP_STRIDE (frame, c);
      guint8 *base = (guint8 *) GST_VIDEO_FRAME_COMP_DATA (frame, c);

      for (guint y = 0; y < ch; y++) {
        const guint8 *src = base + (gsize) y * (gssize) stride;
        ojph::si32 *dst;

        if (line == NULL) {
          GST_ELEMENT_ERROR (self, LIBRARY, ENCODE,
              ("OpenJPH asked for fewer lines than the frame has"), (NULL));
          return NULL;
        }
        if (next_comp != c) {
          GST_ELEMENT_ERROR (self, LIBRARY, ENCODE,
              ("OpenJPH component order mismatch: wanted %u, got %u", c,
                  next_comp), (NULL));
          return NULL;
        }
        if (line->size < cw) {
          GST_ELEMENT_ERROR (self, LIBRARY, ENCODE,
              ("OpenJPH line buffer too small (%" G_GSIZE_FORMAT " < %u)",
                  line->size, cw), (NULL));
          return NULL;
        }

        dst = line->i32;
        if (pstride == 1) {
          for (guint x = 0; x < cw; x++)
            *dst++ = (ojph::si32) src[x];
        } else {
          /* 16-bit little-endian words; GStreamer 10-bit MSBs are zero */
          for (guint x = 0; x < cw; x++)
            *dst++ = (ojph::si32) ((guint16) src[2 * x] |
                ((guint16) src[2 * x + 1] << 8));
        }

        line = codestream.exchange (line, next_comp);
      }
    }

    if (line != NULL) {
      GST_ELEMENT_ERROR (self, LIBRARY, ENCODE,
          ("OpenJPH asked for more lines than the frame has"), (NULL));
      return NULL;
    }

    codestream.flush ();
    codestream.close ();

    gsize size = outfile.get_used_size ();
    outbuf = gst_buffer_new_allocate (NULL, size, NULL);
    if (outbuf == NULL) {
      GST_ELEMENT_ERROR (self, RESOURCE, NO_SPACE_LEFT,
          ("Failed to allocate %" G_GSIZE_FORMAT " byte output buffer", size),
          (NULL));
      return NULL;
    }
    gst_buffer_fill (outbuf, 0, outfile.get_data (), size);
    outfile.close ();
  } catch (const std::exception &e) {
    GST_ELEMENT_ERROR (self, LIBRARY, ENCODE, ("OpenJPH error: %s",
            e.what ()), (NULL));
    return NULL;
  } catch (...) {
    GST_ELEMENT_ERROR (self, LIBRARY, ENCODE, ("OpenJPH unknown error"),
        (NULL));
    return NULL;
  }

  return outbuf;
}

/* ------------------------------------------------------------------ */
/* GstVideoEncoder vmethods                                            */
/* ------------------------------------------------------------------ */

static gboolean
gst_openjph_enc_set_format (GstVideoEncoder * encoder, GstVideoCodecState * state)
{
  GstOpenJphEnc *self = (GstOpenJphEnc *) encoder;
  GstVideoInfo *info = &state->info;
  const GstOpenJphFormatMap *map;

  map = lookup_format (GST_VIDEO_INFO_FORMAT (info));
  if (map == NULL) {
    GST_ERROR_OBJECT (self, "unsupported format %s",
        GST_VIDEO_INFO_NAME (info));
    return FALSE;
  }
  self->fmt = map;

  if (self->input_state)
    gst_video_codec_state_unref (self->input_state);
  self->input_state = gst_video_codec_state_ref (state);
  self->output_negotiated = FALSE;

  /* Declare the output state here rather than on the first frame. Doing it from handle_frame and
   * then calling gst_video_encoder_negotiate() trips a NULL-caps assertion inside the base class's
   * default negotiate (observed: _gst_caps_copy / gst_caps_set_simple criticals, then
   * not-negotiated before a single frame is encoded). */
  {
    GstVideoInfo *info = &state->info;
    GstCaps *caps;
    GstVideoCodecState *ostate;

    caps = gst_caps_new_simple ("image/x-jpc",
        "width", G_TYPE_INT, GST_VIDEO_INFO_WIDTH (info),
        "height", G_TYPE_INT, GST_VIDEO_INFO_HEIGHT (info),
        "framerate", GST_TYPE_FRACTION, GST_VIDEO_INFO_FPS_N (info),
        GST_VIDEO_INFO_FPS_D (info),
        "num-components", G_TYPE_INT, (gint) map->n_components,
        "alignment", G_TYPE_STRING, "frame",
        "sampling", G_TYPE_STRING, map->sampling,
        "colorspace", G_TYPE_STRING, map->colorspace, NULL);

    ostate = gst_video_encoder_set_output_state (encoder, caps, state);
    /* set_output_state takes ownership of caps; unreffing it here frees the caps the src pad
     * then holds, which surfaces as NULL-caps criticals inside the base class's negotiate. */
    if (ostate != NULL)
      gst_video_codec_state_unref (ostate);
    self->output_negotiated = TRUE;
  }

  GST_INFO_OBJECT (self, "%s %ux%u, %u component(s), %u bit, reversible=%d",
      GST_VIDEO_INFO_NAME (info), GST_VIDEO_INFO_WIDTH (info),
      GST_VIDEO_INFO_HEIGHT (info), map->n_components, map->bit_depth,
      self->reversible);

  return TRUE;
}

static GstFlowReturn
gst_openjph_enc_handle_frame (GstVideoEncoder * encoder,
    GstVideoCodecFrame * codec_frame)
{
  GstOpenJphEnc *self = (GstOpenJphEnc *) encoder;
  GstVideoInfo *info = &self->input_state->info;
  GstVideoFrame vframe;
  GstBuffer *outbuf = NULL;

  if (GST_VIDEO_INFO_FORMAT (info) == GST_VIDEO_FORMAT_UNKNOWN)
    return GST_FLOW_NOT_NEGOTIATED;

  /* The output state is declared in set_format; nothing to negotiate per frame. */

  if (!gst_video_frame_map (&vframe, info, codec_frame->input_buffer, GST_MAP_READ)) {
    GST_ERROR_OBJECT (self, "failed to map input frame");
    return GST_FLOW_ERROR;
  }

  outbuf = gst_openjph_enc_encode_frame (self, &vframe);
  gst_video_frame_unmap (&vframe);
  if (outbuf == NULL)
    return GST_FLOW_ERROR;

  GST_BUFFER_PTS (outbuf) = GST_BUFFER_PTS (codec_frame->input_buffer);
  GST_BUFFER_DTS (outbuf) = GST_BUFFER_DTS (codec_frame->input_buffer);
  GST_BUFFER_DURATION (outbuf) = GST_BUFFER_DURATION (codec_frame->input_buffer);
  GST_BUFFER_OFFSET (outbuf) = GST_BUFFER_OFFSET (codec_frame->input_buffer);

  codec_frame->output_buffer = outbuf;

  return gst_video_encoder_finish_frame (encoder, codec_frame);
}

static GstFlowReturn
gst_openjph_enc_finish (GstVideoEncoder * encoder)
{
  (void) encoder;
  return GST_FLOW_OK;
}

/* ------------------------------------------------------------------ */
/* GObject plumbing                                                    */
/* ------------------------------------------------------------------ */

static void
gst_openjph_enc_set_property (GObject * object, guint prop_id,
    const GValue * value, GParamSpec * pspec)
{
  GstOpenJphEnc *self = (GstOpenJphEnc *) object;

  switch (prop_id) {
    case PROP_REVERSIBLE:
      self->reversible = g_value_get_boolean (value);
      break;
    case PROP_QSTEP:
      self->qstep = g_value_get_double (value);
      break;
    case PROP_NUM_DECOMPOSITIONS:
      self->num_decomps = g_value_get_uint (value);
      break;
    case PROP_PROGRESSION_ORDER:
      self->progression = g_value_get_enum (value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
}

static void
gst_openjph_enc_get_property (GObject * object, guint prop_id,
    GValue * value, GParamSpec * pspec)
{
  GstOpenJphEnc *self = (GstOpenJphEnc *) object;

  switch (prop_id) {
    case PROP_REVERSIBLE:
      g_value_set_boolean (value, self->reversible);
      break;
    case PROP_QSTEP:
      g_value_set_double (value, self->qstep);
      break;
    case PROP_NUM_DECOMPOSITIONS:
      g_value_set_uint (value, self->num_decomps);
      break;
    case PROP_PROGRESSION_ORDER:
      g_value_set_enum (value, self->progression);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
}

static void
gst_openjph_enc_finalize (GObject * object)
{
  GstOpenJphEnc *self = (GstOpenJphEnc *) object;

  if (self->input_state)
    gst_video_codec_state_unref (self->input_state);

  G_OBJECT_CLASS (gst_openjph_enc_parent_class)->finalize (object);
}

static void
gst_openjph_enc_class_init (GstOpenJphEncClass * klass)
{
  GObjectClass *gobject_class = G_OBJECT_CLASS (klass);
  GstElementClass *element_class = GST_ELEMENT_CLASS (klass);
  GstVideoEncoderClass *vencoder_class = GST_VIDEO_ENCODER_CLASS (klass);

  gobject_class->set_property = gst_openjph_enc_set_property;
  gobject_class->get_property = gst_openjph_enc_get_property;
  gobject_class->finalize = gst_openjph_enc_finalize;

  g_object_class_install_property (gobject_class, PROP_REVERSIBLE,
      g_param_spec_boolean ("reversible", "Reversible",
          "Use the reversible 5/3 wavelet (mathematically lossless) "
          "instead of the irreversible 9/7 wavelet",
          FALSE, static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));

  g_object_class_install_property (gobject_class, PROP_QSTEP,
      g_param_spec_double ("qstep", "Quantization step",
          "Base quantization step for the irreversible path",
          0.0001, 255.0, 0.0039,
          static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));

  g_object_class_install_property (gobject_class, PROP_NUM_DECOMPOSITIONS,
      g_param_spec_uint ("num-decomps", "Number of decompositions",
          "Number of wavelet decomposition levels",          0, 32, 5,
          static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));

  g_object_class_install_property (gobject_class, PROP_PROGRESSION_ORDER,
      g_param_spec_enum ("progression-order", "Progression order",
          "Codestream progression order", GST_TYPE_OPENJPH_PROGRESSION,
          0, static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));

  gst_element_class_add_static_pad_template (element_class, &sink_template);
  gst_element_class_add_static_pad_template (element_class, &src_template);

  gst_element_class_set_static_metadata (element_class,
      "OpenJPH HTJ2K encoder",
      "Codec/Encoder/Video",
      "Encode video to HTJ2K (JPEG 2000 Part 15) with OpenJPH",
      "OpenStudioRecorder contributors");

  vencoder_class->set_format = GST_DEBUG_FUNCPTR (gst_openjph_enc_set_format);
  vencoder_class->handle_frame =
      GST_DEBUG_FUNCPTR (gst_openjph_enc_handle_frame);
  vencoder_class->finish = GST_DEBUG_FUNCPTR (gst_openjph_enc_finish);

  GST_DEBUG_CATEGORY_INIT (gst_openjph_enc_debug, "openjphenc", 0,
      "OpenJPH HTJ2K encoder");
  gst_type_mark_as_plugin_api (GST_TYPE_OPENJPH_PROGRESSION,
      (GstPluginAPIFlags) 0);
}

static void
gst_openjph_enc_init (GstOpenJphEnc * self)
{
  gst_video_encoder_set_latency (GST_VIDEO_ENCODER (self), 0, 0);
  self->reversible = FALSE;
  self->qstep = 0.0039;
  self->num_decomps = 5;
  self->progression = 0;
  self->input_state = NULL;
  self->output_negotiated = FALSE;
  self->fmt = NULL;
}

/* ------------------------------------------------------------------ */
/* Plugin                                                              */
/* ------------------------------------------------------------------ */

static gboolean
plugin_init (GstPlugin * plugin)
{
  /* SECONDARY, matching openjpegenc. This element produces Part 15 codestreams, and plenty of
   * J2K readers still expect Part 1; taking the auto-plug slot on rank alone would change what
   * unrelated pipelines get. The recorder names the element explicitly, so it does not need rank. */
  return gst_element_register (plugin, "openjphenc", GST_RANK_SECONDARY,
      GST_TYPE_OPENJPH_ENC);
}

#define PACKAGE "openjph"
#define VERSION "0.1.0"
#define ORIGIN "https://github.com/OpenStudioRecorder"

GST_PLUGIN_DEFINE (GST_VERSION_MAJOR, GST_VERSION_MINOR, openjph,
    "OpenJPH HTJ2K encoder", plugin_init, VERSION, "BSD", PACKAGE, ORIGIN)
