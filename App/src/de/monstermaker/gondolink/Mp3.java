package de.monstermaker.gondolink;

import de.sciss.jump3r.mp3.*;
import de.sciss.jump3r.mpg.*;

/** MP3 in fester Bitrate aus 16-Bit-Stereo. Android bringt keinen MP3-Encoder mit, deshalb LAME in Java (jump3r, LGPL). */
final class Mp3 {
  static final int RATE = 44100, KBIT = 256, BYTES_JE_SEKUNDE = KBIT * 1000 / 8;
  private final Lame lame = new Lame();
  private final LameGlobalFlags g;
  private final byte[] aus = new byte[32768];

  Mp3() {
    GetAudio ein = new GetAudio(); GainAnalysis pegel = new GainAnalysis(); BitStream bits = new BitStream();
    Presets vorgaben = new Presets(); QuantizePVT qp = new QuantizePVT(); Quantize q = new Quantize();
    VBRTag vbr = new VBRTag(); Version version = new Version(); ID3Tag id3 = new ID3Tag();
    Reservoir vorrat = new Reservoir(); Takehiro huffman = new Takehiro(); Parse parse = new Parse();
    MPGLib mpg = new MPGLib(); Interface schnitt = new Interface(); Common common = new Common();
    lame.setModules(pegel, bits, vorgaben, qp, q, vbr, version, id3, mpg);
    bits.setModules(pegel, mpg, version, vbr);
    id3.setModules(bits, version);
    vorgaben.setModules(lame);
    q.setModules(bits, vorrat, qp, huffman);
    qp.setModules(huffman, vorrat, lame.enc.psy);
    vorrat.setModules(bits);
    huffman.setModules(qp);
    vbr.setModules(lame, bits, version);
    ein.setModules(parse, mpg);
    parse.setModules(version, id3, vorgaben);
    mpg.setModules(schnitt, common);
    schnitt.setModules(vbr, common);
    g = lame.lame_init();
    g.num_channels = 2;
    g.in_samplerate = g.out_samplerate = RATE;
    g.mode = MPEGMode.JOINT_STEREO;
    g.brate = KBIT;
    g.quality = 7;  // schnell, das schont den Akku
    id3.id3tag_init(g);
    g.write_id3tag_automatic = false;
    g.bWriteVbrTag = false;
    g.findReplayGain = false;
    if (lame.lame_init_params(g) < 0) throw new IllegalStateException("MP3-Encoder startet nicht");
  }

  /** n Werte aus ton, links und rechts im Wechsel */
  byte[] packen(short[] ton, int n) {
    int[] links = new int[n / 2], rechts = new int[n / 2];
    for (int i = 0; i < n / 2; i++) { links[i] = ton[2 * i] << 16; rechts[i] = ton[2 * i + 1] << 16; }
    int k = lame.lame_encode_buffer_int(g, links, rechts, n / 2, aus, 0, aus.length);
    if (k < 0) throw new IllegalStateException("MP3-Encoder: Fehler " + k);
    return java.util.Arrays.copyOf(aus, k);
  }
}
