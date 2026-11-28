using System.Windows.Controls;
using System.Windows.Input;
using RpgMakerBridgeGui.ViewModels;

namespace RpgMakerBridgeGui.Views;

public partial class ActorInspectorView : UserControl
{
    public ActorInspectorView()
    {
        InitializeComponent();
    }

    private void OnEditorGotKeyboardFocus(object sender, KeyboardFocusChangedEventArgs e)
    {
        if (DataContext is ActorInspectorViewModel vm && e.NewFocus is TextBox)
            vm.IsUserEditing = true;
    }
}
