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

    // MIDI out
    const auto f = proc->writeMidiToTemp();
    std::printf ("midi: %s exists=%d\n", f.getFullPathName().toRawUTF8(), (int) f.existsAsFile());

    // state round trip
    juce::MemoryBlock mb;
    proc->getStateInformation (mb);
    auto p2 = std::make_unique<HitTraceProcessor>();
    p2->setStateInformation (mb.getData(), (int) mb.getSize());
    for (int i = 0; i < 100 && (p2->isAnalysing() || ! p2->hasResult()); ++i) pump (100);
    std::printf ("restored: %d samples, %d notes\n", (int) p2->getSamples().size(), (int) p2->getClip().notes.size());
    ed.reset();
    return 0;
}
