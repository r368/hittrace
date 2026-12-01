// Renders the HitTrace editor with demo content to PNG files (dev helper, not shipped).
#include "../src/PluginProcessor.h"
#include "../src/PluginEditor.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File dir (argc > 1 ? juce::String (argv[1]) : juce::String ("/tmp"));
    const juce::File out (argc > 2 ? juce::String (argv[2]) : juce::String ("/tmp"));
    auto proc = std::make_unique<HitTraceProcessor>();
    proc->prepareToPlay (44100.0, 512);

    auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
    std::unique_ptr<juce::AudioProcessorEditor> ed (proc->createEditor());
    pump (100);
    auto snap = [&] (const juce::String& name)
    {
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        juce::PNGImageFormat png;
        auto f = out.getChildFile (name);
        f.deleteFile();
        juce::FileOutputStream os (f);
        png.writeImageToStream (img, os);
        std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
    };
    snap ("01_empty.png");

    using L = gv::Lane;
    proc->addSampleFile (dir.getChildFile ("Kick.wav"), (int) L::Kick);
    proc->addSampleFile (dir.getChildFile ("Snare hard.wav"), (int) L::Snare);
    proc->addSampleFile (dir.getChildFile ("Snare soft.wav"), (int) L::Snare);
    proc->addSampleFile (dir.getChildFile ("Hat closed.wav"), (int) L::HatClosed);
    proc->addSampleFile (dir.getChildFile ("Hat open.wav"), (int) L::HatOpen);
    proc->addSampleFile (dir.getChildFile ("Floor tom.wav"), (int) L::Tom3);
    proc->addSampleFile (dir.getChildFile ("Crash.wav"));
    proc->loadLoopFile (dir.getChildFile ("Loop 96bpm.wav"));
    for (int i = 0; i < 100 && (proc->isAnalysing() || ! proc->hasResult()); ++i) pump (100);
    pump (200);
    std::printf ("status: %s | bpm %.1f bars %d notes %d\n", proc->getStatus().toRawUTF8(), proc->getClip().bpm, proc->getClip().bars, (int) proc->getClip().notes.size());

    // click the snare
    if (auto* e = dynamic_cast<HitTraceEditor*> (ed.get()))
        for (auto* c : e->getChildren())
            if (auto* k = dynamic_cast<ht::KitView*> (c))
            {
                const auto& p = ht::KitView::pieces()[8];
                auto r = k->getLocalBounds().toFloat().reduced (8.0f);
                juce::Point<float> pt (r.getX() + (p.area.getCentreX()) * r.getWidth(), r.getY() + p.area.getCentreY() * r.getHeight());
                if (k->onSelect) { k->setSelected (8); k->onSelect (8); }
                juce::ignoreUnused (pt);
            }
    pump (200);
    snap ("02_loaded.png");

    // fixes by hand
    {
        const auto before = proc->getClip().notes.size();
        const auto first = proc->getClip().notes.front();
        proc->removeHit (first.seconds, first.drum);
        const auto afterRemove = proc->getClip().notes.size();
        proc->addHit (proc->getClip().beatToSeconds (1.5), (int) L::Tom3, 90);
        const auto afterAdd = proc->getClip().notes.size();
        const auto n2 = proc->getClip().notes[3];
        proc->setHitVelocity (n2.seconds, n2.drum, 7);
        bool velOk = false;
        for (auto& n : proc->getClip().notes) if (n.drum == n2.drum && std::abs (n.seconds - n2.seconds) < 1e-6) velOk = n.velocity == 7;
        proc->moveHitToLane (n2.seconds, n2.drum, (int) L::Crash1, 64);
        auto s = proc->getSettings(); s.sensitivity = 0.7f; proc->setSettings (s);   // fixes survive a re-pick
        const auto afterSens = proc->getClip().notes.size();
        std::printf ("edits: %d -> remove %d -> add %d, velocity set %d, after sensitivity change %d notes, %d edits\n",
                     (int) before, (int) afterRemove, (int) afterAdd, (int) velOk, (int) afterSens, proc->numEdits());
        proc->undoEdit();
        std::printf ("after undo: %d edits\n", proc->numEdits());
        s.sensitivity = 0.5f; proc->setSettings (s);
    }
    pump (200);
    snap ("03_edited.png");

    // section: only part of the loop
    {
        const auto whole = proc->getClip().notes.size();
        proc->setSection (2.55, 5.05);   // roughly bar 2 at 96 bpm (2.5 s per bar)
        const auto& c = proc->getClip();
        std::printf ("section %.3f-%.3f: %d notes (whole loop %d), %d bar(s), first note beat %.3f, beatToSeconds(0) %.3f\n",
                     proc->sectionStart(), proc->sectionEnd(), (int) c.notes.size(), (int) whole, c.bars,
                     c.notes.empty() ? -1.0 : c.notes.front().beat, c.beatToSeconds (0.0));
        pump (100);
        snap ("05_section.png");
        const auto secMidi = proc->writeMidiToTemp();
        std::printf ("section midi exists=%d\n", (int) secMidi.existsAsFile());
        proc->setSection (0.0, 0.0);
        std::printf ("whole again: %d notes\n", (int) proc->getClip().notes.size());
    }

    // audio out
    const auto mix = proc->renderAudioToTemp (false);
    const auto stems = proc->renderAudioToTemp (true);
    std::printf ("audio: mix %d file(s), stems %d file(s): %s\n", mix.size(), stems.size(), stems.joinIntoString (" | ").toRawUTF8());

    // MIDI out
    const auto f = proc->writeMidiToTemp();
    std::printf ("midi: %s exists=%d\n", f.getFullPathName().toRawUTF8(), (int) f.existsAsFile());

    // state round trip
    juce::MemoryBlock mb;
    proc->getStateInformation (mb);
    auto p2 = std::make_unique<HitTraceProcessor>();
    p2->setStateInformation (mb.getData(), (int) mb.getSize());
    for (int i = 0; i < 100 && (p2->isAnalysing() || ! p2->hasResult()); ++i) pump (100);
    std::printf ("restored: %d samples, %d notes, %d edits (original %d notes)\n", (int) p2->getSamples().size(),
                 (int) p2->getClip().notes.size(), p2->numEdits(), (int) proc->getClip().notes.size());
    ed.reset();

    // no one-shots: find the sounds in the loop
    {
        auto p3 = std::make_unique<HitTraceProcessor>();
        p3->prepareToPlay (44100.0, 512);
        std::unique_ptr<juce::AudioProcessorEditor> ed3 (p3->createEditor());
        p3->loadLoopFile (dir.getChildFile ("Loop 96bpm.wav"));
        const auto msg = p3->findSoundsInLoop();
        for (int i = 0; i < 100 && (p3->isAnalysing() || ! p3->hasResult()); ++i) pump (100);
        pump (200);
        std::printf ("find sounds: %s\n", msg.toRawUTF8());
        for (auto& smp : p3->getSamples()) std::printf ("   %s -> %s\n", smp->name.toRawUTF8(), ht::laneLabel (smp->lane).toRawUTF8());
        std::printf ("status: %s (analysing %d, result %d)\n", p3->getStatus().toRawUTF8(), (int) p3->isAnalysing(), (int) p3->hasResult());
        pump (3000);
        std::printf ("status later: %s\n", p3->getStatus().toRawUTF8());

        // round 4: other hits of a sound, per-sample match, pick a sound off the waveform, zoom
        const auto ons = p3->onsetTimes();
        std::printf ("onsets: %d\n", (int) ons.size());
        auto hitsOf = [&] (int i) { int c = 0; for (auto& n : p3->getClip().notes) if (n.sample == i) ++c; return c; };
        for (int i = 0; i < (int) p3->getSamples().size(); ++i)
        {
            auto& smp = *p3->getSamples()[(size_t) i];
            if (smp.examples.size() < 2) continue;
            const auto err = p3->stepExample (i, 1);
            for (int k = 0; k < 100 && p3->isAnalysing(); ++k) pump (100);
            pump (500);
            for (int k = 0; k < 100 && p3->isAnalysing(); ++k) pump (100);
            const int base = hitsOf (i);
            p3->setSampleSensitivity (i, -0.5f);
            const int strict = hitsOf (i);
            p3->setSampleSensitivity (i, 0.5f);
            const int loose = hitsOf (i);
            p3->setSampleSensitivity (i, 0.0f);
            std::printf ("sample %s: %d examples, now #%d (%s); hits strict %d / normal %d / loose %d\n", smp.name.toRawUTF8(),
                         (int) smp.examples.size(), smp.exampleIndex + 1, err.isEmpty() ? "ok" : err.toRawUTF8(), strict, base, loose);
            break;
        }
        if (ons.size() > 4)
        {
            const auto err = p3->pickSoundAt (ons[4], (int) gv::Lane::Tom1);
            const auto& last = *p3->getSamples().back();
            std::printf ("picked at %.2f: %s -> %s, %d other hits like it\n", ons[4], err.isEmpty() ? last.name.toRawUTF8() : err.toRawUTF8(),
                         ht::laneLabel (last.lane).toRawUTF8(), (int) last.examples.size() - 1);
            for (int k = 0; k < 100 && p3->isAnalysing(); ++k) pump (100);
            pump (500);
            for (int k = 0; k < 100 && p3->isAnalysing(); ++k) pump (100);
        }
        if (auto* e = dynamic_cast<HitTraceEditor*> (ed3.get()))
            for (auto* c : e->getChildren())
            {
                if (auto* t = dynamic_cast<ht::HitTimeline*> (c))
                {
                    t->zoomBy (0.3, ons.size() > 4 ? ons[4] : 1.0);
                    if (ons.size() > 4) t->highlightHit (ons[4]);
                }
                if (auto* k = dynamic_cast<ht::KitView*> (c))
                    if (k->onSelect) { k->setSelected (8); k->onSelect (8); }
            }
        pump (300);
        auto img = ed3->createComponentSnapshot (ed3->getLocalBounds(), true, 1.0f);
        juce::PNGImageFormat png;
        auto f3 = out.getChildFile ("04_found.png");
        f3.deleteFile();
        juce::FileOutputStream os (f3);
        png.writeImageToStream (img, os);
        ed3.reset();
    }
    return 0;
}
