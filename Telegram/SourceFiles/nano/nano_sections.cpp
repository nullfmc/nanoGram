/*
nanoGram: Material 3 list-detail sections. Contacts and calls open on the
right like a chat instead of a box over a dimmed window.
*/
#include "nano/nano_sections.h"

#include "boxes/peer_list_box.h"
#include "boxes/peer_list_controllers.h"
#include "calls/calls_box_controller.h"
#include "main/main_session.h"
#include "nano/nano_options.h"
#include "settings/settings_common_session.h"
#include "ui/vertical_list.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_dialogs.h"
#include "styles/style_settings.h"

namespace Nano {
namespace {

// A peer list controller hosted by a section, with its delegate.
template <typename Controller>
not_null<PeerListContent*> AddPeerList(
		not_null<Ui::VerticalLayout*> container,
		std::unique_ptr<Controller> controller) {
	struct State {
		std::unique_ptr<Controller> controller;
		std::unique_ptr<PeerListContentDelegateSimple> delegate;
	};
	const auto content = container->add(
		object_ptr<PeerListContent>(container, controller.get()));
	const auto state = content->lifetime().template make_state<State>();
	state->controller = std::move(controller);
	state->delegate = std::make_unique<PeerListContentDelegateSimple>();
	state->delegate->setContent(content);
	state->controller->setDelegate(state->delegate.get());
	return content;
}

class ContactsSection : public ::Settings::Section<ContactsSection> {
public:
	ContactsSection(
			QWidget *parent,
			not_null<Window::SessionController*> controller)
	: Section(parent, controller) {
		const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
		const auto search = content->add(
			object_ptr<Ui::InputField>(
				content,
				st::dialogsFilter,
				rpl::single(Text("Поиск контактов", "Search contacts"))),
			style::margins(
				st::boxRowPadding.left(),
				style::ConvertScale(8),
				st::boxRowPadding.right(),
				style::ConvertScale(8)));
		Ui::AddSkip(content);
		const auto list = AddPeerList(
			content,
			std::make_unique<ContactsBoxController>(&controller->session()));
		search->changes() | rpl::on_next([=] {
			list->searchQueryChanged(search->getLastText().trimmed());
		}, search->lifetime());
		Ui::ResizeFitChild(this, content);
	}

	[[nodiscard]] rpl::producer<QString> title() override {
		return rpl::single(Text("Контакты", "Contacts"));
	}

};

class CallsSection : public ::Settings::Section<CallsSection> {
public:
	CallsSection(
			QWidget *parent,
			not_null<Window::SessionController*> controller)
	: Section(parent, controller) {
		const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
		Ui::AddSkip(content);
		AddPeerList(
			content,
			std::make_unique<::Calls::BoxController>(controller));
		Ui::ResizeFitChild(this, content);
	}

	[[nodiscard]] rpl::producer<QString> title() override {
		return rpl::single(Text("Звонки", "Calls"));
	}

};

} // namespace

void ShowContactsSection(not_null<Window::SessionController*> controller) {
	controller->showSettings(ContactsSection::Id());
}

void ShowCallsSection(not_null<Window::SessionController*> controller) {
	controller->showSettings(CallsSection::Id());
}

} // namespace Nano
