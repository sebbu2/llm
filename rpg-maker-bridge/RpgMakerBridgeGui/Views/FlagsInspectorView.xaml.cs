using System.Windows.Controls;
using RpgMakerBridgeGui.Models;
using RpgMakerBridgeGui.ViewModels;

namespace RpgMakerBridgeGui.Views;

public partial class FlagsInspectorView : UserControl
{
    public FlagsInspectorView()
    {
        InitializeComponent();
    }

    private async void OnVariableCellEditEnding(object sender, DataGridCellEditEndingEventArgs e)
    {
        if (e.EditAction == DataGridEditAction.Commit &&
            e.Row.Item is VariableRowViewModel row &&
            DataContext is FlagsInspectorViewModel vm)
        {
            await vm.SetVariableAsync(row);
        }
    }
}
