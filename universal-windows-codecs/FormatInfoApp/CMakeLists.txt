add_executable(FormatInfoApp WIN32
    App.xaml
    App.xaml.cs
    MainWindow.xaml
    MainWindow.xaml.cs
)

set_target_properties(FormatInfoApp PROPERTIES
    DOTNET_TARGET_FRAMEWORK "net8.0-windows"
    VS_GLOBAL_UseWPF "true"
    VS_GLOBAL_Deterministic "true"
    VS_GLOBAL_ContinuousIntegrationBuild "true"
)
