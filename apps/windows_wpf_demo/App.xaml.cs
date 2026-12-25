using System.Windows;

namespace AxiomWpfDemo;

public partial class App : Application
{
    private void StartBoard(object sender, StartupEventArgs e)
    {
        try
        {
            MainWindow = new BoardWindow(new DemoArtwork());
            MainWindow.Show();
        }
        catch (Exception error)
        {
            MessageBox.Show(error.Message, "Axiom WPF Demo", MessageBoxButton.OK, MessageBoxImage.Error);
            Shutdown(1);
        }
    }
}
