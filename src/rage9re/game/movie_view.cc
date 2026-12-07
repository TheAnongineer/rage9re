// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/movie_view.h"

#include <algorithm>
#include <exception>

namespace rage9re {

namespace {

int MainClass(const abc::File& file) {
  for (size_t i = 0; i < file.instances.size(); ++i) {
    std::string name = file.name(file.instances[i].name);
    if (name.size() >= 6 && name.compare(name.size() - 6, 6, "::Main") == 0)
      return int(i);
  }
  return -1;
}

}  // namespace

MovieView::MovieView(const gfx::Movie& movie, int character, std::string name)
    : movie_(&movie),
      name_(std::move(name)),
      instance_(std::make_unique<SymbolInstance>(movie, character)) {}

MovieView::~MovieView() = default;

std::unique_ptr<MovieView> MovieView::Load(GfxLibrary& library,
                                           const std::string& name,
                                           int character) {
  try {
    const gfx::Movie& movie = library.movie(name);
    auto view =
        std::unique_ptr<MovieView>(new MovieView(movie, character, name));
    view->start();
    Log("MovieView: %s%s%s.", name.c_str(),
        view->vm_ ? " with AVM2" : " without AVM2",
        view->report() && !view->report()->failures.empty() ? " (AVM2 failures)"
                                                            : "");
    return view;
  } catch (const std::exception& e) {
    Log("MovieView: %s is unavailable: %s", name.c_str(), e.what());
    return nullptr;
  }
}

void MovieView::start() {
  if (movie_->abc.empty()) return;
  try {
    abc_ = std::make_unique<abc::File>(abc::File::Parse(movie_->abc));
    vm_ = std::make_unique<avm2::Vm>(*abc_);
    if (!vm_->LoadScripts())
      Log("MovieView: %s script loading reported failures.", name_.c_str());
    vm_->InitializeAllClasses();
    int main = MainClass(*abc_);
    if (main >= 0) root_ = vm_->ConstructClass(main, {});
    const avm2::RunReport& report = vm_->report();
    Log("MovieView: %s AVM2 scripts=%zu classes=%zu methods=%zu "
        "instructions=%zu failures=%zu.",
        name_.c_str(), report.scripts, report.classesInitialized,
        report.methods, report.instructions, report.failures.size());
    for (size_t i = 0; i < report.failures.size() && i < 8; ++i)
      Log("MovieView: %s AVM2 failure %zu: %s", name_.c_str(), i + 1,
          report.failures[i].c_str());
  } catch (const std::exception& e) {
    Log("MovieView: %s AVM2 failed: %s", name_.c_str(), e.what());
    root_ = avm2::Value();
    vm_.reset();
  }
}

void MovieView::update(double seconds) {
  if (!instance_ || seconds <= 0) return;
  clock_ += seconds;
  const double step = 1.0 / std::max(1.0, double(movie_->frameRate));
  int guard = 0;
  while (clock_ >= step && guard++ < 240) {
    clock_ -= step;
    instance_->advance();
    if (vm_ && root_.isObject()) vm_->RunFrameScripts(root_);
  }
}

void MovieView::draw(VectorSceneBuilder& out, const gfx::Matrix& world,
                     const gfx::ColorTransform& color) const {
  if (instance_) instance_->draw(out, world, color);
}

const avm2::RunReport* MovieView::report() const {
  return vm_ ? &vm_->report() : nullptr;
}

}  // namespace rage9re
