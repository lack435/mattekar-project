// The renderer's instrument tables: which synthesis voice stands in for each recorded timbre,
// and which bank instrument plays it. Split from AcMusicRenderer.cpp, which keeps the scores'
// dispatch and the clock (the voices are in AcMusicRendererVoices.cpp).

#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"

FAcMusicRenderer::ETimbre FAcMusicRenderer::SynthesisTimbre(ETimbre Timbre)
{
	// Developer synthesis comparisons approximate the newer recorded instruments.
	switch (Timbre)
	{
	case ETimbre::ConcertFlute: return ETimbre::Flute;
	case ETimbre::Psaltery: return ETimbre::Pluck;
	case ETimbre::Tambourine: return ETimbre::Shaker;
	case ETimbre::FingerCymbal:
	case ETimbre::Gong: return ETimbre::Bell;
	case ETimbre::Timpani:
	case ETimbre::BassDrum: return ETimbre::Drum;
	case ETimbre::Horn:
	case ETimbre::Clarinet: return ETimbre::Reed;
	case ETimbre::CelloTremolo: return ETimbre::Bowed;
	case ETimbre::WineGlass:
	case ETimbre::BowedVibraphone: return ETimbre::Bell;
	case ETimbre::OceanDrum: return ETimbre::Shaker;
	case ETimbre::Guiro: return ETimbre::Wood;
	case ETimbre::Tuba: return ETimbre::Reed;
	case ETimbre::CelloSpiccato:
	case ETimbre::CelloSpiccatoSoft: return ETimbre::PizzicatoCello;
	case ETimbre::Anvil: return ETimbre::Bell;
	case ETimbre::ViolinSection: return ETimbre::Violin;
	case ETimbre::ViolaSection: return ETimbre::Bowed;
	case ETimbre::Oboe: return ETimbre::Reed;
	case ETimbre::AltoRecorder:
	case ETimbre::FluteVibrato:
	case ETimbre::BassRecorder: return ETimbre::Flute;
	case ETimbre::MutedHorn: return ETimbre::Reed;
	case ETimbre::Strumstick: return ETimbre::Pluck;
	case ETimbre::Vibraphone:
	case ETimbre::HandChimes:
	case ETimbre::SuspendedCymbal: return ETimbre::Bell;
	case ETimbre::ViolinTremolo: return ETimbre::Violin;
	case ETimbre::Contrabass: return ETimbre::Bowed;
	case ETimbre::Trombone: return ETimbre::Reed;
	case ETimbre::Marimba: return ETimbre::Pluck;
	case ETimbre::Piano:
	case ETimbre::Xylophone: return ETimbre::Pluck;
	case ETimbre::Organ: return ETimbre::Flute;
	case ETimbre::ConcertHarp: return ETimbre::Harp;
	case ETimbre::ContrabassPizzicato:
	case ETimbre::ViolinPizzicato: return ETimbre::PizzicatoCello;
	case ETimbre::ContrabassTremolo:
	case ETimbre::ViolaTremolo: return ETimbre::Bowed;
	case ETimbre::TrumpetHarmon:
	case ETimbre::TrumpetStaccato:
	case ETimbre::BassoonStaccato: return ETimbre::Reed;
	case ETimbre::ContrabassVibrato: return ETimbre::Bowed;
	case ETimbre::ViolinSpiccato:
	case ETimbre::ContrabassSpiccato: return ETimbre::PizzicatoCello;
	case ETimbre::Ratchet:
	case ETimbre::Claves:
	case ETimbre::SlitDrum: return ETimbre::Wood;
	case ETimbre::Tom:
	case ETimbre::Conga: return ETimbre::Drum;
	case ETimbre::Ocarina: return ETimbre::Flute;
	case ETimbre::TubularBells: return ETimbre::Bell;
	case ETimbre::Harpsichord:
	case ETimbre::Balafon:
	case ETimbre::Mbira:
	case ETimbre::HarpsichordItalian:
	case ETimbre::MbiraNyunga: return ETimbre::Pluck;
	case ETimbre::WoodClick:
	case ETimbre::Vibraslap: return ETimbre::Wood;
	case ETimbre::DrumRub:
	case ETimbre::Bongo:
	case ETimbre::SnareTap:
	case ETimbre::Cajon: return ETimbre::Drum;
	case ETimbre::BrakeDrum:
	case ETimbre::Glockenspiel:
	case ETimbre::BellTree:
	case ETimbre::BrakeDrumBowed:
	case ETimbre::VibraRing:
	case ETimbre::Cowbell: return ETimbre::Bell;
	case ETimbre::Didgeridoo:
	case ETimbre::TenorSax:
	case ETimbre::Saxello: return ETimbre::Reed;
	case ETimbre::Maraca:
	case ETimbre::Bubbles: return ETimbre::Shaker;
	case ETimbre::RenaissanceOrgan: return ETimbre::Flute;
	case ETimbre::Harmonica:
	case ETimbre::TromboneBuzz:
	case ETimbre::TubaStaccato:
	case ETimbre::HornStaccato:
	case ETimbre::ClarinetStaccato: return ETimbre::Reed;
	case ETimbre::Cabasa: return ETimbre::Shaker;
	case ETimbre::Slapstick: return ETimbre::Wood;
	case ETimbre::TubularGlockenspiel:
	case ETimbre::Triangle:
	case ETimbre::Agogo:
	case ETimbre::ClashCymbal:
	case ETimbre::Flexatone: return ETimbre::Bell;
	case ETimbre::RopeSnareOff:
	case ETimbre::RopeSnareOn:
	case ETimbre::GiantHandDrum: return ETimbre::Drum;
	case ETimbre::PiccoloStaccato: return ETimbre::Flute;
	case ETimbre::ViolaPizzicato: return ETimbre::PizzicatoCello;
	case ETimbre::GrandPiano: return ETimbre::Pluck;
	case ETimbre::OcarinaStaccato:
	case ETimbre::BassRecorderStaccato: return ETimbre::Flute;
	case ETimbre::TromboneFall:
	case ETimbre::OboeStaccato:
	case ETimbre::TenorSaxStaccato: return ETimbre::Reed;
	case ETimbre::GongScrape:
	case ETimbre::CymbalBowed: return ETimbre::Bell;
	case ETimbre::TambourineRoll:
	case ETimbre::HiHat:
	case ETimbre::CamoShaker:
	case ETimbre::SirenWhistle: return ETimbre::Shaker;
	case ETimbre::DanTranhTremolo:
	case ETimbre::HarpsichordLute:
	case ETimbre::BalafonHard: return ETimbre::Pluck;
	case ETimbre::GiantStickDrum:
	case ETimbre::BassDrumLarge: return ETimbre::Drum;
	case ETimbre::GuiroScrape: return ETimbre::Wood;
	case ETimbre::TubaSustain:
	case ETimbre::TrumpetStraightMute:
	case ETimbre::SaxelloStaccato: return ETimbre::Reed;
	case ETimbre::TimpaniRoll:
	case ETimbre::TimpaniSnare:
	case ETimbre::GiantMalletDrum: return ETimbre::Drum;
	case ETimbre::ViolaSpiccato: return ETimbre::PizzicatoCello;
	case ETimbre::Zap:
	case ETimbre::BallWhistle: return ETimbre::Shaker;
	case ETimbre::SoloViolinTremolo: return ETimbre::Violin;
	case ETimbre::CymbalBowedSmall: return ETimbre::Bell;
	case ETimbre::TenorRecorderStaccato: return ETimbre::Flute;
	case ETimbre::BalafonTraditional: return ETimbre::Pluck;
	case ETimbre::LogDrum: return ETimbre::Wood;
	case ETimbre::Clavisynth: return ETimbre::Pluck;
	case ETimbre::ToyWhistle: return ETimbre::Flute;
	case ETimbre::MusicalSawHeld: return ETimbre::Pad;
	case ETimbre::BigCatCello:
	case ETimbre::CelloCluster:
	case ETimbre::ViolaHarmony: return ETimbre::Bowed;
	case ETimbre::CelloSwarm: return ETimbre::Bowed;
	case ETimbre::ClassicalGuitar: return ETimbre::Pluck;
	case ETimbre::ButtonAccordion: return ETimbre::Reed;
	case ETimbre::Hang: return ETimbre::Bell;
	case ETimbre::SneakyBass: return ETimbre::PizzicatoCello;
	case ETimbre::SoloViolinSpiccato: return ETimbre::PizzicatoCello;
	case ETimbre::BaritoneSaxSubtone: return ETimbre::Reed;
	case ETimbre::BassDrumCrescendo: return ETimbre::Drum;
	case ETimbre::ConcertGong: return ETimbre::Bell;
	case ETimbre::TimpaniCascade: return ETimbre::Drum;
	case ETimbre::BagpipeDrone: return ETimbre::Reed;
	case ETimbre::ClarinetChalumeau: return ETimbre::Reed;
	case ETimbre::GrandPianoStaccato:
	case ETimbre::GrandPianoAccent:
	case ETimbre::OsirisPiano:
	case ETimbre::OsirisPianoPedal: return ETimbre::Pluck;
	case ETimbre::StruckGlass: return ETimbre::Bell;
	case ETimbre::OldTrombone: return ETimbre::Reed;
	case ETimbre::HarpsichordEnglish: return ETimbre::Pluck;
	case ETimbre::SnareDrum: return ETimbre::Drum;
	case ETimbre::WarTuba: return ETimbre::Reed;
	case ETimbre::CelloSectionHigh: return ETimbre::Bowed;
	case ETimbre::KalimbaTanzania: return ETimbre::Pluck;
	case ETimbre::FrameDrumSmall: return ETimbre::Drum;
	case ETimbre::Darbuka: return ETimbre::Drum;
	case ETimbre::Oud:
	case ETimbre::DanTranh: return ETimbre::Pluck;
	case ETimbre::BaritoneSax: return ETimbre::Reed;
	case ETimbre::KalimbaKenya: return ETimbre::Pluck;
	case ETimbre::CongaOpen: return ETimbre::Drum;
	case ETimbre::TomMalletTuned: return ETimbre::Drum;
	case ETimbre::HarpsichordFrench: return ETimbre::Pluck;
	case ETimbre::TrumpetSustain: return ETimbre::Reed;
	case ETimbre::TubularBells2: return ETimbre::Bell;
	case ETimbre::OcarinaSmall: return ETimbre::Flute;
	case ETimbre::FolkHarpLow: return ETimbre::Pluck;
	case ETimbre::CelloSectionLow: return ETimbre::Bowed;
	case ETimbre::ViolinForte: return ETimbre::Violin;
	case ETimbre::TomMallet: return ETimbre::Drum;
	case ETimbre::WarTubaStaccato: return ETimbre::Reed;
	case ETimbre::TenorSaxVibrato: return ETimbre::Reed;
	case ETimbre::GrandPianoPedalHigh: return ETimbre::Pluck;
	case ETimbre::ContrabassLow: return ETimbre::Bowed;
	case ETimbre::SleighBells: return ETimbre::Shaker;
	case ETimbre::Claps: return ETimbre::Wood;
	default: return Timbre;
	}
}

EAcMusicSampleInstrument FAcMusicRenderer::SampleInstrument(ETimbre Timbre) const
{
	switch (Timbre)
	{
	case ETimbre::Reed: return EAcMusicSampleInstrument::Reed;
	case ETimbre::Violin: return EAcMusicSampleInstrument::Violin;
	case ETimbre::PizzicatoCello: return EAcMusicSampleInstrument::PizzicatoCello;
	case ETimbre::Harp: return EAcMusicSampleInstrument::Pluck;
	case ETimbre::Bowed: return EAcMusicSampleInstrument::Bowed;
	case ETimbre::Drum: return UsesDesertPalette() ? EAcMusicSampleInstrument::Darbuka : EAcMusicSampleInstrument::Drum;
	case ETimbre::Flute: return EAcMusicSampleInstrument::Flute;
	case ETimbre::Pluck:
		return ScoreParameters.Region == EAcMusicRegion::Aluvian ? EAcMusicSampleInstrument::PizzicatoCello
			: ScoreParameters.Region == EAcMusicRegion::Sho ? EAcMusicSampleInstrument::DanTranh
			: UsesDesertPalette() ? EAcMusicSampleInstrument::Oud : EAcMusicSampleInstrument::Pluck;
	case ETimbre::Shaker: return EAcMusicSampleInstrument::Shaker;
	case ETimbre::ConcertFlute: return EAcMusicSampleInstrument::ConcertFlute;
	case ETimbre::Psaltery: return EAcMusicSampleInstrument::Psaltery;
	case ETimbre::Tambourine: return EAcMusicSampleInstrument::Tambourine;
	case ETimbre::FingerCymbal: return EAcMusicSampleInstrument::FingerCymbal;
	case ETimbre::Timpani: return EAcMusicSampleInstrument::Timpani;
	case ETimbre::BassDrum: return EAcMusicSampleInstrument::BassDrum;
	case ETimbre::Gong: return EAcMusicSampleInstrument::Gong;
	case ETimbre::Horn: return EAcMusicSampleInstrument::Horn;
	case ETimbre::WineGlass: return EAcMusicSampleInstrument::WineGlass;
	case ETimbre::BowedVibraphone: return EAcMusicSampleInstrument::BowedVibraphone;
	case ETimbre::Clarinet: return EAcMusicSampleInstrument::Clarinet;
	case ETimbre::CelloTremolo: return EAcMusicSampleInstrument::CelloTremolo;
	case ETimbre::OceanDrum: return EAcMusicSampleInstrument::OceanDrum;
	case ETimbre::Guiro: return EAcMusicSampleInstrument::Guiro;
	case ETimbre::Tuba: return EAcMusicSampleInstrument::Tuba;
	case ETimbre::Anvil: return EAcMusicSampleInstrument::Anvil;
	case ETimbre::CelloSpiccato: return EAcMusicSampleInstrument::CelloSpiccato;
	case ETimbre::CelloSpiccatoSoft: return EAcMusicSampleInstrument::CelloSpiccatoSoft;
	case ETimbre::ViolinSection: return EAcMusicSampleInstrument::ViolinSection;
	case ETimbre::ViolaSection: return EAcMusicSampleInstrument::ViolaSection;
	case ETimbre::Oboe: return EAcMusicSampleInstrument::Oboe;
	case ETimbre::AltoRecorder: return EAcMusicSampleInstrument::AltoRecorder;
	case ETimbre::MutedHorn: return EAcMusicSampleInstrument::MutedHorn;
	case ETimbre::FluteVibrato: return EAcMusicSampleInstrument::FluteVibrato;
	case ETimbre::Strumstick: return EAcMusicSampleInstrument::Strumstick;
	case ETimbre::BassRecorder: return EAcMusicSampleInstrument::BassRecorder;
	case ETimbre::Vibraphone: return EAcMusicSampleInstrument::Vibraphone;
	case ETimbre::HandChimes: return EAcMusicSampleInstrument::HandChimes;
	case ETimbre::ViolinTremolo: return EAcMusicSampleInstrument::ViolinTremolo;
	case ETimbre::Contrabass: return EAcMusicSampleInstrument::Contrabass;
	case ETimbre::SuspendedCymbal: return EAcMusicSampleInstrument::SuspendedCymbal;
	case ETimbre::Trombone: return EAcMusicSampleInstrument::Trombone;
	case ETimbre::Marimba: return EAcMusicSampleInstrument::Marimba;
	case ETimbre::Piano: return EAcMusicSampleInstrument::Piano;
	case ETimbre::Organ: return EAcMusicSampleInstrument::Organ;
	case ETimbre::ConcertHarp: return EAcMusicSampleInstrument::ConcertHarp;
	case ETimbre::Xylophone: return EAcMusicSampleInstrument::Xylophone;
	case ETimbre::ContrabassPizzicato: return EAcMusicSampleInstrument::ContrabassPizzicato;
	case ETimbre::ContrabassTremolo: return EAcMusicSampleInstrument::ContrabassTremolo;
	case ETimbre::ViolaTremolo: return EAcMusicSampleInstrument::ViolaTremolo;
	case ETimbre::ViolinPizzicato: return EAcMusicSampleInstrument::ViolinPizzicato;
	case ETimbre::TrumpetHarmon: return EAcMusicSampleInstrument::TrumpetHarmon;
	case ETimbre::ContrabassVibrato: return EAcMusicSampleInstrument::ContrabassVibrato;
	case ETimbre::ViolinSpiccato: return EAcMusicSampleInstrument::ViolinSpiccato;
	case ETimbre::Ratchet: return EAcMusicSampleInstrument::Ratchet;
	case ETimbre::Tom: return EAcMusicSampleInstrument::Tom;
	case ETimbre::TrumpetStaccato: return EAcMusicSampleInstrument::TrumpetStaccato;
	case ETimbre::ContrabassSpiccato: return EAcMusicSampleInstrument::ContrabassSpiccato;
	case ETimbre::Conga: return EAcMusicSampleInstrument::Conga;
	case ETimbre::Ocarina: return EAcMusicSampleInstrument::Ocarina;
	case ETimbre::Claves: return EAcMusicSampleInstrument::Claves;
	case ETimbre::BassoonStaccato: return EAcMusicSampleInstrument::BassoonStaccato;
	case ETimbre::SlitDrum: return EAcMusicSampleInstrument::SlitDrum;
	case ETimbre::TubularBells: return EAcMusicSampleInstrument::TubularBells;
	case ETimbre::Harpsichord: return EAcMusicSampleInstrument::Harpsichord;
	case ETimbre::WoodClick: return EAcMusicSampleInstrument::WoodClick;
	case ETimbre::DrumRub: return EAcMusicSampleInstrument::DrumRub;
	case ETimbre::Balafon: return EAcMusicSampleInstrument::Balafon;
	case ETimbre::Bongo: return EAcMusicSampleInstrument::Bongo;
	case ETimbre::Mbira: return EAcMusicSampleInstrument::Mbira;
	case ETimbre::BrakeDrum: return EAcMusicSampleInstrument::BrakeDrum;
	case ETimbre::Glockenspiel: return EAcMusicSampleInstrument::Glockenspiel;
	case ETimbre::BellTree: return EAcMusicSampleInstrument::BellTree;
	case ETimbre::Didgeridoo: return EAcMusicSampleInstrument::Didgeridoo;
	case ETimbre::Maraca: return EAcMusicSampleInstrument::Maraca;
	case ETimbre::HarpsichordItalian: return EAcMusicSampleInstrument::HarpsichordItalian;
	case ETimbre::SnareTap: return EAcMusicSampleInstrument::SnareTap;
	case ETimbre::TenorSax: return EAcMusicSampleInstrument::TenorSax;
	case ETimbre::Bubbles: return EAcMusicSampleInstrument::Bubbles;
	case ETimbre::RenaissanceOrgan: return EAcMusicSampleInstrument::RenaissanceOrgan;
	case ETimbre::BrakeDrumBowed: return EAcMusicSampleInstrument::BrakeDrumBowed;
	case ETimbre::VibraRing: return EAcMusicSampleInstrument::VibraRing;
	case ETimbre::Saxello: return EAcMusicSampleInstrument::Saxello;
	case ETimbre::Cajon: return EAcMusicSampleInstrument::Cajon;
	case ETimbre::MbiraNyunga: return EAcMusicSampleInstrument::MbiraNyunga;
	case ETimbre::Cowbell: return EAcMusicSampleInstrument::Cowbell;
	case ETimbre::Vibraslap: return EAcMusicSampleInstrument::Vibraslap;
	case ETimbre::Harmonica: return EAcMusicSampleInstrument::Harmonica;
	case ETimbre::Cabasa: return EAcMusicSampleInstrument::Cabasa;
	case ETimbre::TromboneBuzz: return EAcMusicSampleInstrument::TromboneBuzz;
	case ETimbre::Slapstick: return EAcMusicSampleInstrument::Slapstick;
	case ETimbre::TubularGlockenspiel: return EAcMusicSampleInstrument::TubularGlockenspiel;
	case ETimbre::Triangle: return EAcMusicSampleInstrument::Triangle;
	case ETimbre::TubaStaccato: return EAcMusicSampleInstrument::TubaStaccato;
	case ETimbre::RopeSnareOff: return EAcMusicSampleInstrument::RopeSnareOff;
	case ETimbre::PiccoloStaccato: return EAcMusicSampleInstrument::PiccoloStaccato;
	case ETimbre::Agogo: return EAcMusicSampleInstrument::Agogo;
	case ETimbre::ViolaPizzicato: return EAcMusicSampleInstrument::ViolaPizzicato;
	case ETimbre::ClashCymbal: return EAcMusicSampleInstrument::ClashCymbal;
	case ETimbre::HornStaccato: return EAcMusicSampleInstrument::HornStaccato;
	case ETimbre::RopeSnareOn: return EAcMusicSampleInstrument::RopeSnareOn;
	case ETimbre::ClarinetStaccato: return EAcMusicSampleInstrument::ClarinetStaccato;
	case ETimbre::Flexatone: return EAcMusicSampleInstrument::Flexatone;
	case ETimbre::GrandPiano: return EAcMusicSampleInstrument::GrandPiano;
	case ETimbre::GiantHandDrum: return EAcMusicSampleInstrument::GiantHandDrum;
	case ETimbre::OcarinaStaccato: return EAcMusicSampleInstrument::OcarinaStaccato;
	case ETimbre::SirenWhistle: return EAcMusicSampleInstrument::SirenWhistle;
	case ETimbre::TromboneFall: return EAcMusicSampleInstrument::TromboneFall;
	case ETimbre::GongScrape: return EAcMusicSampleInstrument::GongScrape;
	case ETimbre::OboeStaccato: return EAcMusicSampleInstrument::OboeStaccato;
	case ETimbre::TambourineRoll: return EAcMusicSampleInstrument::TambourineRoll;
	case ETimbre::DanTranhTremolo: return EAcMusicSampleInstrument::DanTranhTremolo;
	case ETimbre::CymbalBowed: return EAcMusicSampleInstrument::CymbalBowed;
	case ETimbre::TenorSaxStaccato: return EAcMusicSampleInstrument::TenorSaxStaccato;
	case ETimbre::GiantStickDrum: return EAcMusicSampleInstrument::GiantStickDrum;
	case ETimbre::BassDrumLarge: return EAcMusicSampleInstrument::BassDrumLarge;
	case ETimbre::HarpsichordLute: return EAcMusicSampleInstrument::HarpsichordLute;
	case ETimbre::HiHat: return EAcMusicSampleInstrument::HiHat;
	case ETimbre::BalafonHard: return EAcMusicSampleInstrument::BalafonHard;
	case ETimbre::GuiroScrape: return EAcMusicSampleInstrument::GuiroScrape;
	case ETimbre::BassRecorderStaccato: return EAcMusicSampleInstrument::BassRecorderStaccato;
	case ETimbre::CamoShaker: return EAcMusicSampleInstrument::CamoShaker;
	case ETimbre::TubaSustain: return EAcMusicSampleInstrument::TubaSustain;
	case ETimbre::TimpaniRoll: return EAcMusicSampleInstrument::TimpaniRoll;
	case ETimbre::ViolaSpiccato: return EAcMusicSampleInstrument::ViolaSpiccato;
	case ETimbre::Zap: return EAcMusicSampleInstrument::Zap;
	case ETimbre::SoloViolinTremolo: return EAcMusicSampleInstrument::SoloViolinTremolo;
	case ETimbre::CymbalBowedSmall: return EAcMusicSampleInstrument::CymbalBowedSmall;
	case ETimbre::TrumpetStraightMute: return EAcMusicSampleInstrument::TrumpetStraightMute;
	case ETimbre::TimpaniSnare: return EAcMusicSampleInstrument::TimpaniSnare;
	case ETimbre::SaxelloStaccato: return EAcMusicSampleInstrument::SaxelloStaccato;
	case ETimbre::GiantMalletDrum: return EAcMusicSampleInstrument::GiantMalletDrum;
	case ETimbre::TenorRecorderStaccato: return EAcMusicSampleInstrument::TenorRecorderStaccato;
	case ETimbre::BallWhistle: return EAcMusicSampleInstrument::BallWhistle;
	case ETimbre::BalafonTraditional: return EAcMusicSampleInstrument::BalafonTraditional;
	case ETimbre::LogDrum: return EAcMusicSampleInstrument::LogDrum;
	case ETimbre::Clavisynth: return EAcMusicSampleInstrument::Clavisynth;
	case ETimbre::ToyWhistle: return EAcMusicSampleInstrument::ToyWhistle;
	case ETimbre::SleighBells: return EAcMusicSampleInstrument::SleighBells;
	case ETimbre::MusicalSawHeld: return EAcMusicSampleInstrument::MusicalSawHeld;
	case ETimbre::BigCatCello: return EAcMusicSampleInstrument::BigCatCello;
	case ETimbre::CelloCluster: return EAcMusicSampleInstrument::CelloCluster;
	case ETimbre::CelloSwarm: return EAcMusicSampleInstrument::CelloSwarm;
	case ETimbre::ViolaHarmony: return EAcMusicSampleInstrument::ViolaHarmony;
	case ETimbre::ClassicalGuitar: return EAcMusicSampleInstrument::ClassicalGuitar;
	case ETimbre::ButtonAccordion: return EAcMusicSampleInstrument::ButtonAccordion;
	case ETimbre::Hang: return EAcMusicSampleInstrument::Hang;
	case ETimbre::SneakyBass: return EAcMusicSampleInstrument::SneakyBass;
	case ETimbre::SoloViolinSpiccato: return EAcMusicSampleInstrument::SoloViolinSpiccato;
	case ETimbre::BaritoneSaxSubtone: return EAcMusicSampleInstrument::BaritoneSaxSubtone;
	case ETimbre::BassDrumCrescendo: return EAcMusicSampleInstrument::BassDrumCrescendo;
	case ETimbre::ConcertGong: return EAcMusicSampleInstrument::ConcertGong;
	case ETimbre::TimpaniCascade: return EAcMusicSampleInstrument::TimpaniCascade;
	case ETimbre::BagpipeDrone: return EAcMusicSampleInstrument::BagpipeDrone;
	case ETimbre::ClarinetChalumeau: return EAcMusicSampleInstrument::ClarinetChalumeau;
	case ETimbre::GrandPianoStaccato: return EAcMusicSampleInstrument::GrandPianoStaccato;
	case ETimbre::GrandPianoAccent: return EAcMusicSampleInstrument::GrandPianoAccent;
	case ETimbre::OsirisPiano: return EAcMusicSampleInstrument::OsirisPiano;
	case ETimbre::OsirisPianoPedal: return EAcMusicSampleInstrument::OsirisPianoPedal;
	case ETimbre::StruckGlass: return EAcMusicSampleInstrument::StruckGlass;
	case ETimbre::OldTrombone: return EAcMusicSampleInstrument::OldTrombone;
	case ETimbre::HarpsichordEnglish: return EAcMusicSampleInstrument::HarpsichordEnglish;
	case ETimbre::SnareDrum: return EAcMusicSampleInstrument::SnareDrum;
	case ETimbre::WarTuba: return EAcMusicSampleInstrument::WarTuba;
	case ETimbre::CelloSectionHigh: return EAcMusicSampleInstrument::CelloSectionHigh;
	case ETimbre::KalimbaTanzania: return EAcMusicSampleInstrument::KalimbaTanzania;
	case ETimbre::FrameDrumSmall: return EAcMusicSampleInstrument::FrameDrumSmall;
	// The darbuka itself, wherever it plays (the Drum timbre becomes one only in desert palettes).
	case ETimbre::Darbuka: return EAcMusicSampleInstrument::Darbuka;
	case ETimbre::Oud: return EAcMusicSampleInstrument::Oud;
	case ETimbre::DanTranh: return EAcMusicSampleInstrument::DanTranh;
	case ETimbre::BaritoneSax: return EAcMusicSampleInstrument::BaritoneSax;
	case ETimbre::KalimbaKenya: return EAcMusicSampleInstrument::KalimbaKenya;
	case ETimbre::CongaOpen: return EAcMusicSampleInstrument::CongaOpen;
	case ETimbre::TomMalletTuned: return EAcMusicSampleInstrument::TomMalletTuned;
	case ETimbre::HarpsichordFrench: return EAcMusicSampleInstrument::HarpsichordFrench;
	case ETimbre::TrumpetSustain: return EAcMusicSampleInstrument::TrumpetSustain;
	case ETimbre::TubularBells2: return EAcMusicSampleInstrument::TubularBells2;
	case ETimbre::OcarinaSmall: return EAcMusicSampleInstrument::OcarinaSmall;
	case ETimbre::FolkHarpLow: return EAcMusicSampleInstrument::FolkHarpLow;
	case ETimbre::CelloSectionLow: return EAcMusicSampleInstrument::CelloSectionLow;
	case ETimbre::ViolinForte: return EAcMusicSampleInstrument::ViolinForte;
	case ETimbre::TomMallet: return EAcMusicSampleInstrument::TomMallet;
	case ETimbre::WarTubaStaccato: return EAcMusicSampleInstrument::WarTuba;
	case ETimbre::TenorSaxVibrato: return EAcMusicSampleInstrument::TenorSaxVibrato;
	case ETimbre::GrandPianoPedalHigh: return EAcMusicSampleInstrument::GrandPianoPedalHigh;
	case ETimbre::ContrabassLow: return EAcMusicSampleInstrument::ContrabassLow;
	case ETimbre::Claps: return EAcMusicSampleInstrument::Claps;
	default: return EAcMusicSampleInstrument::Wood;
	}
}
